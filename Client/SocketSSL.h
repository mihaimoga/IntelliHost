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
	CSocketSSL() noexcept;
	CSocketSSL(const CSocketSSL&) = delete;
	CSocketSSL(CSocketSSL&&) = delete;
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

	CSocketSSL& operator=(const CSocketSSL&) = delete;
	CSocketSSL& operator=(CSocketSSL&&) = delete;

	/** Connects, then performs the TLS client handshake (no SNI / host name check). */
	void Connect(const SOCKADDR* pSockAddr, int nSockAddrLen) const;

	/** Creates a socket, connects, and performs the TLS client handshake using sHostAddress for SNI and verification. */
	void CreateAndConnect(const std::string& sHostAddress, UINT nHostPort, int nSocketType = SOCK_STREAM, int nFamily = AF_UNSPEC, int nProtocolType = 0);

	/** Accepts a connection and performs the TLS server handshake on it. */
	void Accept(CSocketSSL& objConnectedSocket, SOCKADDR* pSockAddr = nullptr, int* pSockAddrLen = nullptr) const;

	/** Sends the TLS close_notify (for nHow 1 or 2), then shuts the socket down. */
	void ShutDown(int nHow) const;

	/** Reads decrypted data; nFlags may contain MSG_PEEK. Returns 0 when the peer closed the connection. */
	int Receive(void* pBuffer, int nBufLen, int nFlags = 0) const;

	/** Not supported over TLS: throws while a TLS session is active, otherwise behaves like CSocketSTL. */
	int ReceiveFrom(void* pBuffer, int nBufLen, SOCKADDR* pSockAddr, int* pSockAddrLen, int nFlags = 0) const;
	int ReceiveFrom(void* pBuffer, int nBufLen, String& strSocketAddress, UINT& nSocketPort, int nReceiveFromFlags = 0, int nAddressToStringFlags = 0) const;

	/** Encrypts and sends data; nFlags is ignored. Returns the number of bytes sent. */
	int Send(const void* pBuffer, int nBufLen, int nFlags = 0) const;

	/** Not supported over TLS: throws while a TLS session is active, otherwise behaves like CSocketSTL. */
	int SendTo(const void* pBuffer, int nBufLen, const SOCKADDR* pSockAddr, int nSockAddrLen, int nFlags = 0) const;
	int SendTo(const void* pBuffer, int nBufLen, UINT nHostPort, const String& strHostAddress, int nFlags = 0) const;

protected:
	struct SSLCtxDeleter { void operator()(SSL_CTX* p) const noexcept { SSL_CTX_free(p); } };
	struct SSLDeleter { void operator()(SSL* p) const noexcept { SSL_free(p); } };

	/** Returns the shared context, creating it on first use. */
	SSL_CTX* GetContext() const;
	/** Runs the client or server handshake on the connected socket, waiting as needed on non-blocking sockets. */
	void Handshake(bool bServer, const std::string& sHostName) const;
	/** Throws a CSocketException for a failed SSL_* call. */
	[[noreturn]] static void ThrowError(SSL* pSSL, int nResult);

	mutable std::shared_ptr<SSL_CTX> m_pCtx; ///< shared with sockets returned by Accept()
	mutable std::unique_ptr<SSL, SSLDeleter> m_pSSL; ///< TLS session, null until the handshake succeeds
	bool m_bVerifyPeer; ///< verify the peer certificate
};

#endif //SOCKETSSL_H
