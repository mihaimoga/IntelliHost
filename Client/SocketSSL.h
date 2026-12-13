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

#ifndef SOCKETSSL_H
#define SOCKETSSL_H

#include "SocketSTL.h"

#include <memory>
#include <string>

#include <openssl/ssl.h>

/**
 * TLS socket built on OpenSSL. It exposes the same interface as CSocketSTL
 * (same method names and signatures); stream traffic is encrypted, and the TLS
 * handshake is performed by Connect()/CreateAndConnect() (client role) and
 * Accept() (server role, which needs LoadCertificate()).
 * Datagram methods are not available once a TLS session is active.
 * Failures are reported by throwing CSocketException; TLS-level failures carry
 * the OpenSSL error code (see ERR_error_string).
 */
class CSocketSSL : public CSocketSTL
{
public:
	// Constructors / Destructors

	/** Creates an unconnected socket with peer verification enabled. */
	CSocketSSL() noexcept;
	/** Copying is not allowed (the socket and TLS session are uniquely owned). */
	CSocketSSL(const CSocketSSL&) = delete;
	/** Moving is not allowed. */
	CSocketSSL(CSocketSSL&&) = delete;
	/** Closes the TLS session and the socket. */
	~CSocketSSL() noexcept override;

	/** Shuts down the TLS session (if any) and closes the socket; safe to call repeatedly. */
	void Close() noexcept;

	// TLS configuration (call before Connect/Accept)

	/**
	 * Loads the certificate chain and private key used in the server role.
	 * @param sCertificateFile PEM certificate chain file
	 * @param sPrivateKeyFile PEM private key file
	 * @throws CSocketException on failure
	 */
	void LoadCertificate(const std::string& sCertificateFile, const std::string& sPrivateKeyFile);

	/**
	 * Sets the CA bundle used to verify the peer; the system default store is used otherwise.
	 * @param sCAFile PEM file with trusted CA certificates
	 * @throws CSocketException on failure
	 */
	void LoadCABundle(const std::string& sCAFile);

	/**
	 * Enables or disables peer certificate (and, as client, host name) verification.
	 * It is enabled by default for the client role.
	 * @param bVerify true to verify the peer, false to accept any certificate (insecure)
	 */
	void SetVerifyPeer(bool bVerify) noexcept { m_bVerifyPeer = bVerify; }

	/** @return true if a TLS session is established */
	[[nodiscard]] bool IsSecure() const noexcept { return m_pSSL != nullptr; }

	// Attributes

	/**
	 * Takes ownership of an existing handle (plain, no TLS session), closing any socket already held.
	 * @param hSocket handle to adopt
	 */
	void Attach(SOCKET hSocket) noexcept;

	/**
	 * Releases ownership without closing the socket; the TLS session is discarded without a close_notify.
	 * @return the handle that was held (INVALID_SOCKET if none)
	 */
	SOCKET Detach() noexcept;

	// Methods

	/** Copy assignment is not allowed. */
	CSocketSSL& operator=(const CSocketSSL&) = delete;
	/** Move assignment is not allowed. */
	CSocketSSL& operator=(CSocketSSL&&) = delete;

	/**
	 * Connects, then performs the TLS client handshake (no SNI / host name check).
	 * @param pSockAddr address to connect to
	 * @param nSockAddrLen size of pSockAddr in bytes
	 * @throws CSocketException on connection or handshake failure
	 */
	void Connect(const SOCKADDR* pSockAddr, int nSockAddrLen) const;

	/**
	 * Creates a socket, connects, and performs the TLS client handshake using sHostAddress for SNI and verification.
	 * The socket is closed if the handshake fails.
	 * @param sHostAddress host name or IP address
	 * @param nHostPort port to connect to
	 * @param nSocketType socket type (SOCK_STREAM for TLS)
	 * @param nFamily address family (AF_UNSPEC lets the resolver choose)
	 * @param nProtocolType protocol (0 selects the default)
	 * @throws CSocketException on failure
	 */
	void CreateAndConnect(const std::string& sHostAddress, UINT nHostPort, int nSocketType = SOCK_STREAM, int nFamily = AF_UNSPEC, int nProtocolType = 0);

	/**
	 * Accepts a connection and performs the TLS server handshake on it.
	 * The accepted socket inherits the TLS context and verification setting; it is closed if the handshake fails.
	 * @param objConnectedSocket receives the accepted connection
	 * @param pSockAddr optional, receives the peer address
	 * @param pSockAddrLen optional, in/out size of pSockAddr
	 * @throws CSocketException on failure
	 */
	void Accept(CSocketSSL& objConnectedSocket, SOCKADDR* pSockAddr = nullptr, int* pSockAddrLen = nullptr) const;

	/**
	 * Sends the TLS close_notify (for nHow 1 or 2), then shuts the socket down.
	 * @param nHow direction to shut down (0 receive, 1 send, 2 both)
	 * @throws CSocketException on failure
	 */
	void ShutDown(int nHow) const;

	/**
	 * Reads decrypted data; nFlags may contain MSG_PEEK.
	 * @param pBuffer destination buffer
	 * @param nBufLen buffer size in bytes
	 * @param nFlags receive flags
	 * @return bytes read, or 0 when the peer closed the connection
	 * @throws CSocketException on error (including "would block" on non-blocking sockets)
	 */
	int Receive(void* pBuffer, int nBufLen, int nFlags = 0) const;

	/**
	 * Not supported over TLS: throws while a TLS session is active, otherwise behaves like CSocketSTL.
	 * @param pBuffer destination buffer
	 * @param nBufLen buffer size in bytes
	 * @param pSockAddr receives the sender address
	 * @param pSockAddrLen in/out size of pSockAddr
	 * @param nFlags receive flags
	 * @return bytes received
	 * @throws CSocketException if a TLS session is active or on error
	 */
	int ReceiveFrom(void* pBuffer, int nBufLen, SOCKADDR* pSockAddr, int* pSockAddrLen, int nFlags = 0) const;

	/**
	 * Not supported over TLS; string-address overload of ReceiveFrom().
	 * @param pBuffer destination buffer
	 * @param nBufLen buffer size in bytes
	 * @param strSocketAddress receives the sender address as text
	 * @param nSocketPort receives the sender port
	 * @param nReceiveFromFlags receive flags
	 * @param nAddressToStringFlags flags for the address-to-string conversion
	 * @return bytes received
	 * @throws CSocketException if a TLS session is active or on error
	 */
	int ReceiveFrom(void* pBuffer, int nBufLen, String& strSocketAddress, UINT& nSocketPort, int nReceiveFromFlags = 0, int nAddressToStringFlags = 0) const;

	/**
	 * Encrypts and sends data; nFlags is ignored over TLS.
	 * @param pBuffer data to send
	 * @param nBufLen size of data in bytes
	 * @param nFlags send flags (plain sockets only)
	 * @return number of bytes sent
	 * @throws CSocketException on error (including "would block" on non-blocking sockets)
	 */
	int Send(const void* pBuffer, int nBufLen, int nFlags = 0) const;

	/**
	 * Not supported over TLS: throws while a TLS session is active, otherwise behaves like CSocketSTL.
	 * @param pBuffer data to send
	 * @param nBufLen size of data in bytes
	 * @param pSockAddr destination address
	 * @param nSockAddrLen size of pSockAddr in bytes
	 * @param nFlags send flags
	 * @return bytes sent
	 * @throws CSocketException if a TLS session is active or on error
	 */
	int SendTo(const void* pBuffer, int nBufLen, const SOCKADDR* pSockAddr, int nSockAddrLen, int nFlags = 0) const;

	/**
	 * Not supported over TLS; string-address overload of SendTo().
	 * @param pBuffer data to send
	 * @param nBufLen size of data in bytes
	 * @param nHostPort destination port
	 * @param strHostAddress destination host name or address
	 * @param nFlags send flags
	 * @return bytes sent
	 * @throws CSocketException if a TLS session is active or on error
	 */
	int SendTo(const void* pBuffer, int nBufLen, UINT nHostPort, const String& strHostAddress, int nFlags = 0) const;

protected:
	/** Deleter releasing an SSL_CTX. */
	struct SSLCtxDeleter { void operator()(SSL_CTX* p) const noexcept { SSL_CTX_free(p); } };
	/** Deleter releasing an SSL session. */
	struct SSLDeleter { void operator()(SSL* p) const noexcept { SSL_free(p); } };

	/**
	 * Returns the shared context, creating it on first use.
	 * @throws CSocketException if the context cannot be created
	 */
	SSL_CTX* GetContext() const;

	/**
	 * Runs the client or server handshake on the connected socket, waiting as needed on non-blocking sockets.
	 * @param bServer true for the server role
	 * @param sHostName client role: name for SNI and verification (may be empty)
	 * @throws CSocketException on failure
	 */
	void Handshake(bool bServer, const std::string& sHostName) const;

	/**
	 * Throws a CSocketException for a failed SSL_* call.
	 * @param pSSL session the call was made on
	 * @param nResult value returned by the failed call
	 * @throws CSocketException always
	 */
	[[noreturn]] static void ThrowError(SSL* pSSL, int nResult);

	mutable std::shared_ptr<SSL_CTX> m_pCtx; ///< shared with sockets returned by Accept()
	mutable std::unique_ptr<SSL, SSLDeleter> m_pSSL; ///< TLS session, null until the handshake succeeds
	bool m_bVerifyPeer; ///< verify the peer certificate
};

#endif //SOCKETSSL_H
