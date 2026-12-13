/* Copyright (C) 2026 Stefan-Mihai MOGA
This file is part of IntelliHost application developed by Stefan-Mihai MOGA.
IntelliHost is a simpler, flexible, lower-cost SharePoint alternative.

IntelliHost is free software: you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the Open
Source Initiative, either version 3 of the License, or any later version.

IntelliHost is distributed in the hope that it will be useful, but
WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with
IntelliHost. If not, see <http://www.opensource.org/licenses/gpl-3.0.html>*/

#include "SocketSSL.h"

#include <cerrno>
#include <climits>

#if !defined(_WIN32)
#include <arpa/inet.h>
#endif

#include <openssl/err.h>
#include <openssl/x509v3.h>

namespace
{
	// Portable error codes and accessor for the last socket error
#if defined(_WIN32)
	constexpr int kInvalid = WSAEINVAL;
	constexpr int kWouldBlock = WSAEWOULDBLOCK;
	constexpr int kNotSupported = WSAEOPNOTSUPP;
	constexpr int kNotConnected = WSAENOTCONN;
	int LastSocketError() noexcept { return ::WSAGetLastError(); }
#else
	constexpr int kInvalid = EINVAL;
	constexpr int kWouldBlock = EWOULDBLOCK;
	constexpr int kNotSupported = EOPNOTSUPP;
	constexpr int kNotConnected = ENOTCONN;
	int LastSocketError() noexcept { return errno; }
#endif

	/** Timeout value meaning "wait forever" for IsReadible()/IsWritable(). */
	constexpr DWORD kInfinite = static_cast<DWORD>(-1);

	/**
	 * Pops the OpenSSL error at the top of the queue and clears the rest.
	 * @param nFallback code returned when the queue is empty
	 * @return the OpenSSL error code, or nFallback if none
	 */
	int TakeSSLError(int nFallback) noexcept
	{
		const unsigned long nCode{ ERR_get_error() };
		ERR_clear_error();
		return nCode != 0 ? static_cast<int>(nCode) : nFallback;
	}
}

/** Creates an unconnected socket; peer verification is on by default. */
CSocketSSL::CSocketSSL() noexcept : m_bVerifyPeer{ true }
{
}

/** Releases the TLS session and the socket. */
CSocketSSL::~CSocketSSL() noexcept
{
	Close();
}

/**
 * Sends close_notify (best effort), frees the TLS session and closes the socket.
 */
void CSocketSSL::Close() noexcept
{
	if (m_pSSL != nullptr)
	{
		if (m_hSocket != INVALID_SOCKET)
			SSL_shutdown(m_pSSL.get()); // best effort; a non-blocking socket may not complete it
		m_pSSL.reset();
	}
	ERR_clear_error(); // don't leak stale errors to later calls on this thread
	CSocketSTL::Close();
}

/**
 * Adopts an existing plain socket, closing any socket currently held.
 *
 * @param hSocket handle to take ownership of.
 */
void CSocketSSL::Attach(SOCKET hSocket) noexcept
{
	if (m_hSocket != INVALID_SOCKET)
		Close();
	m_pSSL.reset(); // the adopted socket has no TLS session
	CSocketSTL::Attach(hSocket);
}

/**
 * Releases the socket without closing it; the TLS session is dropped without close_notify.
 *
 * @return the released handle (INVALID_SOCKET if none).
 */
SOCKET CSocketSSL::Detach() noexcept
{
	m_pSSL.reset(); // the session cannot outlive our ownership of the socket
	return CSocketSTL::Detach();
}

/**
 * Returns the shared SSL_CTX, creating a TLS context with secure defaults on first use.
 *
 * @throws CSocketException if the context cannot be created.
 */
SSL_CTX* CSocketSSL::GetContext() const
{
	if (m_pCtx == nullptr)
	{
		SSL_CTX* pCtx{ SSL_CTX_new(TLS_method()) }; // negotiates the highest version both sides support
		if (pCtx == nullptr)
			throw CSocketException(TakeSSLError(kInvalid));
		m_pCtx.reset(pCtx, SSLCtxDeleter{});
		SSL_CTX_set_default_verify_paths(pCtx); // system trust store, overridable by LoadCABundle()
		SSL_CTX_set_min_proto_version(pCtx, TLS1_2_VERSION); // refuse SSLv3/TLS 1.0/1.1
		// Allow the buffer address to change between retries and partial writes (needed for non-blocking use)
		SSL_CTX_set_mode(pCtx, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER | SSL_MODE_ENABLE_PARTIAL_WRITE);
	}
	return m_pCtx.get();
}

/**
 * Loads the server certificate chain and private key, and checks they match.
 *
 * @param sCertificateFile PEM certificate chain file.
 * @param sPrivateKeyFile  PEM private key file.
 * @throws CSocketException on failure.
 */
void CSocketSSL::LoadCertificate(const std::string& sCertificateFile, const std::string& sPrivateKeyFile)
{
	SSL_CTX* pCtx{ GetContext() };
	if (SSL_CTX_use_certificate_chain_file(pCtx, sCertificateFile.c_str()) != 1
		|| SSL_CTX_use_PrivateKey_file(pCtx, sPrivateKeyFile.c_str(), SSL_FILETYPE_PEM) != 1
		|| SSL_CTX_check_private_key(pCtx) != 1)
		throw CSocketException(TakeSSLError(kInvalid));
}

/**
 * Sets the CA bundle used to verify the peer.
 *
 * @param sCAFile PEM file with trusted CA certificates.
 * @throws CSocketException on failure.
 */
void CSocketSSL::LoadCABundle(const std::string& sCAFile)
{
	if (SSL_CTX_load_verify_locations(GetContext(), sCAFile.c_str(), nullptr) != 1)
		throw CSocketException(TakeSSLError(kInvalid));
}

/**
 * Translates a failed SSL_* call into a CSocketException.
 * WANT_READ/WANT_WRITE become "would block" so non-blocking callers can retry.
 *
 * @param pSSL    session the call was made on.
 * @param nResult value returned by the failed call.
 * @throws CSocketException always.
 */
void CSocketSSL::ThrowError(SSL* pSSL, const int nResult)
{
	const int nSSLError{ SSL_get_error(pSSL, nResult) };
	switch (nSSLError)
	{
	case SSL_ERROR_WANT_READ:
	case SSL_ERROR_WANT_WRITE:
		ERR_clear_error();
		throw CSocketException(kWouldBlock);
	case SSL_ERROR_SYSCALL:
	{
		const int nError{ ERR_peek_error() != 0 ? TakeSSLError(kInvalid) : LastSocketError() };
		throw CSocketException(nError != 0 ? nError : kNotConnected); // 0: peer dropped without close_notify
	}
	default:
		throw CSocketException(TakeSSLError(kInvalid));
	}
}

/**
 * Performs the TLS handshake; the session is kept only if it succeeds.
 *
 * @param bServer   true for the server (accept) role.
 * @param sHostName client role: name for SNI and certificate verification (may be empty).
 * @throws CSocketException on failure.
 */
void CSocketSSL::Handshake(const bool bServer, const std::string& sHostName) const
{
	if (m_hSocket == INVALID_SOCKET)
		throw CSocketException(kNotConnected);

	std::unique_ptr<SSL, SSLDeleter> pSSL{ SSL_new(GetContext()) };
	if (pSSL == nullptr)
		throw CSocketException(TakeSSLError(kInvalid));
	if (SSL_set_fd(pSSL.get(), static_cast<int>(m_hSocket)) != 1)
		throw CSocketException(TakeSSLError(kInvalid));

	if (!bServer)
	{
		SSL_set_verify(pSSL.get(), m_bVerifyPeer ? SSL_VERIFY_PEER : SSL_VERIFY_NONE, nullptr);
		if (!sHostName.empty())
		{
			if (SSL_set_tlsext_host_name(pSSL.get(), sHostName.c_str()) != 1)
				throw CSocketException(TakeSSLError(kInvalid));
			if (m_bVerifyPeer)
			{
				// An IP literal must match a certificate IP entry, a name must match a DNS entry
				X509_VERIFY_PARAM* pParam{ SSL_get0_param(pSSL.get()) };
				unsigned char arrAddress[16];
				if (inet_pton(AF_INET, sHostName.c_str(), arrAddress) == 1 || inet_pton(AF_INET6, sHostName.c_str(), arrAddress) == 1)
				{
					if (X509_VERIFY_PARAM_set1_ip_asc(pParam, sHostName.c_str()) != 1)
						throw CSocketException(TakeSSLError(kInvalid));
				}
				else
				{
					X509_VERIFY_PARAM_set_hostflags(pParam, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
					if (X509_VERIFY_PARAM_set1_host(pParam, sHostName.c_str(), 0) != 1)
						throw CSocketException(TakeSSLError(kInvalid));
				}
			}
		}
	}

	// Drive the handshake, waiting for the socket when it would block
	while (true)
	{
		ERR_clear_error();
		const int nResult{ bServer ? SSL_accept(pSSL.get()) : SSL_connect(pSSL.get()) };
		if (nResult == 1)
			break;
		const int nSSLError{ SSL_get_error(pSSL.get(), nResult) };
		if (nSSLError == SSL_ERROR_WANT_READ)
			(void)IsReadible(kInfinite);
		else if (nSSLError == SSL_ERROR_WANT_WRITE)
			(void)IsWritable(kInfinite);
		else
		{
			if (nSSLError == SSL_ERROR_SSL && !bServer)
			{
				const long nVerify{ SSL_get_verify_result(pSSL.get()) };
				if (nVerify != X509_V_OK) // report the certificate problem rather than the generic alert
				{
					ERR_clear_error();
					throw CSocketException(static_cast<int>(nVerify));
				}
			}
			ThrowError(pSSL.get(), nResult);
		}
	}
	m_pSSL = std::move(pSSL); // publish the session only after a successful handshake
}

/**
 * Connects, then performs the TLS client handshake (no SNI / host name check).
 *
 * @param pSockAddr    address to connect to.
 * @param nSockAddrLen size of pSockAddr in bytes.
 * @throws CSocketException on failure.
 */
void CSocketSSL::Connect(const SOCKADDR* pSockAddr, const int nSockAddrLen) const
{
	CSocketSTL::Connect(pSockAddr, nSockAddrLen);
	Handshake(false, std::string{});
}

/**
 * Creates a socket, connects and performs the TLS client handshake, using the host for SNI and verification.
 * The socket is closed if the handshake fails.
 *
 * @param sHostAddress  host name or IP address.
 * @param nHostPort     port to connect to.
 * @param nSocketType   socket type.
 * @param nFamily       address family.
 * @param nProtocolType protocol.
 * @throws CSocketException on failure.
 */
void CSocketSSL::CreateAndConnect(const std::string& sHostAddress, const UINT nHostPort, const int nSocketType, const int nFamily, const int nProtocolType)
{
	CSocketSTL::CreateAndConnect(sHostAddress, nHostPort, nSocketType, nFamily, nProtocolType);
	try
	{
		Handshake(false, sHostAddress);
	}
	catch (...)
	{
		Close();
		throw;
	}
}

/**
 * Accepts a connection and performs the TLS server handshake on it.
 * The accepted socket shares this socket's context (certificate) and is closed if the handshake fails.
 *
 * @param objConnectedSocket receives the accepted connection.
 * @param pSockAddr          optional, receives the peer address.
 * @param pSockAddrLen       optional, in/out size of pSockAddr.
 * @throws CSocketException on failure.
 */
void CSocketSSL::Accept(CSocketSSL& objConnectedSocket, SOCKADDR* pSockAddr, int* pSockAddrLen) const
{
	CSocketSTL::Accept(objConnectedSocket, pSockAddr, pSockAddrLen);
	objConnectedSocket.m_pSSL.reset();
	objConnectedSocket.m_pCtx = m_pCtx; // inherit the certificate and CA configuration
	objConnectedSocket.m_bVerifyPeer = m_bVerifyPeer;
	try
	{
		objConnectedSocket.Handshake(true, std::string{});
	}
	catch (...)
	{
		objConnectedSocket.Close();
		throw;
	}
}

/**
 * Sends close_notify when the send side is shut down, then shuts the socket down.
 *
 * @param nHow 0 receive, 1 send, 2 both.
 * @throws CSocketException on failure.
 */
void CSocketSSL::ShutDown(const int nHow) const
{
	if (m_pSSL != nullptr && (nHow == 1 || nHow == 2)) // only when we stop sending
	{
		ERR_clear_error();
		const int nResult{ SSL_shutdown(m_pSSL.get()) };
		if (nResult < 0)
		{
			const int nSSLError{ SSL_get_error(m_pSSL.get(), nResult) };
			// An incomplete (non-blocking) shutdown is not an error
			if (nSSLError != SSL_ERROR_WANT_READ && nSSLError != SSL_ERROR_WANT_WRITE)
				ThrowError(m_pSSL.get(), nResult);
		}
	}
	CSocketSTL::ShutDown(nHow);
}

/**
 * Reads decrypted data (plain recv when no TLS session is active).
 *
 * @param pBuffer destination buffer.
 * @param nBufLen buffer size in bytes.
 * @param nFlags  receive flags; MSG_PEEK leaves the data queued.
 * @return bytes read, or 0 when the peer closed the connection.
 * @throws CSocketException on error, including "would block" on non-blocking sockets.
 */
int CSocketSSL::Receive(void* pBuffer, const int nBufLen, const int nFlags) const
{
	if (m_pSSL == nullptr)
		return CSocketSTL::Receive(pBuffer, nBufLen, nFlags);
	if (pBuffer == nullptr || nBufLen < 0)
		throw CSocketException(kInvalid);
	if (nBufLen == 0)
		return 0;

	ERR_clear_error();
	size_t nRead{ 0 };
	const int nResult{ (nFlags & MSG_PEEK) != 0
		? SSL_peek_ex(m_pSSL.get(), pBuffer, static_cast<size_t>(nBufLen), &nRead)
		: SSL_read_ex(m_pSSL.get(), pBuffer, static_cast<size_t>(nBufLen), &nRead) };
	if (nResult == 1)
		return static_cast<int>(nRead);

	const int nSSLError{ SSL_get_error(m_pSSL.get(), nResult) };
	if (nSSLError == SSL_ERROR_ZERO_RETURN)
		return 0; // close_notify received
	if (nSSLError == SSL_ERROR_SYSCALL && ERR_peek_error() == 0 && LastSocketError() == 0)
		return 0; // peer closed without close_notify
	ThrowError(m_pSSL.get(), nResult);
}

/**
 * Datagram receive; not supported while a TLS session is active.
 *
 * @param pBuffer      destination buffer.
 * @param nBufLen      buffer size in bytes.
 * @param pSockAddr    receives the sender address.
 * @param pSockAddrLen in/out size of pSockAddr.
 * @param nFlags       receive flags.
 * @return bytes received.
 * @throws CSocketException if TLS is active or on error.
 */
int CSocketSSL::ReceiveFrom(void* pBuffer, const int nBufLen, SOCKADDR* pSockAddr, int* pSockAddrLen, const int nFlags) const
{
	if (m_pSSL != nullptr) // TLS is stream-only
		throw CSocketException(kNotSupported);
	return CSocketSTL::ReceiveFrom(pBuffer, nBufLen, pSockAddr, pSockAddrLen, nFlags);
}

/**
 * Datagram receive with a textual sender address; not supported while a TLS session is active.
 *
 * @param pBuffer                destination buffer.
 * @param nBufLen                buffer size in bytes.
 * @param strSocketAddress       receives the sender address as text.
 * @param nSocketPort            receives the sender port.
 * @param nReceiveFromFlags      receive flags.
 * @param nAddressToStringFlags  address conversion flags.
 * @return bytes received.
 * @throws CSocketException if TLS is active or on error.
 */
int CSocketSSL::ReceiveFrom(void* pBuffer, const int nBufLen, String& strSocketAddress, UINT& nSocketPort, const int nReceiveFromFlags, const int nAddressToStringFlags) const
{
	if (m_pSSL != nullptr)
		throw CSocketException(kNotSupported);
	return CSocketSTL::ReceiveFrom(pBuffer, nBufLen, strSocketAddress, nSocketPort, nReceiveFromFlags, nAddressToStringFlags);
}

/**
 * Encrypts and sends data (plain send when no TLS session is active).
 *
 * @param pBuffer data to send.
 * @param nBufLen size of data in bytes.
 * @param nFlags  send flags; ignored over TLS.
 * @return number of bytes sent (may be partial).
 * @throws CSocketException on error, including "would block" on non-blocking sockets.
 */
int CSocketSSL::Send(const void* pBuffer, const int nBufLen, const int nFlags) const
{
	if (m_pSSL == nullptr)
		return CSocketSTL::Send(pBuffer, nBufLen, nFlags);
	if (pBuffer == nullptr || nBufLen < 0)
		throw CSocketException(kInvalid);
	if (nBufLen == 0)
		return 0;

	ERR_clear_error();
	size_t nWritten{ 0 };
	const int nResult{ SSL_write_ex(m_pSSL.get(), pBuffer, static_cast<size_t>(nBufLen), &nWritten) };
	if (nResult == 1)
		return static_cast<int>(nWritten);
	ThrowError(m_pSSL.get(), nResult);
}

/**
 * Datagram send; not supported while a TLS session is active.
 *
 * @param pBuffer      data to send.
 * @param nBufLen      size of data in bytes.
 * @param pSockAddr    destination address.
 * @param nSockAddrLen size of pSockAddr in bytes.
 * @param nFlags       send flags.
 * @return bytes sent.
 * @throws CSocketException if TLS is active or on error.
 */
int CSocketSSL::SendTo(const void* pBuffer, const int nBufLen, const SOCKADDR* pSockAddr, const int nSockAddrLen, const int nFlags) const
{
	if (m_pSSL != nullptr)
		throw CSocketException(kNotSupported);
	return CSocketSTL::SendTo(pBuffer, nBufLen, pSockAddr, nSockAddrLen, nFlags);
}

/**
 * Datagram send to a textual address; not supported while a TLS session is active.
 *
 * @param pBuffer        data to send.
 * @param nBufLen        size of data in bytes.
 * @param nHostPort      destination port.
 * @param strHostAddress destination host name or address.
 * @param nFlags         send flags.
 * @return bytes sent.
 * @throws CSocketException if TLS is active or on error.
 */
int CSocketSSL::SendTo(const void* pBuffer, const int nBufLen, const UINT nHostPort, const String& strHostAddress, const int nFlags) const
{
	if (m_pSSL != nullptr)
		throw CSocketException(kNotSupported);
	return CSocketSTL::SendTo(pBuffer, nBufLen, nHostPort, strHostAddress, nFlags);
}
