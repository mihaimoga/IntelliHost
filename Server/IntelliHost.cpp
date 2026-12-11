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

/**
 * @file IntelliHost.cpp
 * @brief IntelliHost token server: accepts client connections, speaks the framed
 * ENQ/ACK/NAK/EOT protocol, generates tokens and stores them in the database.
 */

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <string>
#include <memory>
#include <random>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN // keep windows.h from pulling in winsock.h (SocketSTL.h uses winsock2.h)
#endif
#ifndef NOMINMAX
#define NOMINMAX // keep windows.h from defining min/max macros
#endif
#define SECURITY_WIN32
#include <windows.h>
#include <secext.h>
#pragma comment(lib, "Secur32.lib")
#else
#include <pwd.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include "../Client/SHA256.h"
#include "../Client/SocketSTL.h"
#include "../Client/tinyxml2.h"
#include "IntelliData.h"

/// @brief Port the server listens on (from IntelliHost.xml).
std::string g_strServerPort;
/// @brief Host name of the database server.
std::string g_strHostName;
/// @brief Port of the database server.
std::string g_strHostPort;
/// @brief Name of the database to connect to.
std::string g_strDatabase;
/// @brief Database user name.
std::string g_strUsername;
/// @brief Database password.
std::string g_strPassword;

// ASCII control characters used to frame and acknowledge packets

#define STX 0x02  // Start of Text - marks the beginning of a data packet
#define ETX 0x03  // End of Text - marks the end of a data packet
#define EOT 0x04  // End of Transmission - signals end of communication
#define ENQ 0x05  // Enquiry - requests acknowledgment from receiver
#define ACK 0x06  // Acknowledgment - confirms successful receipt
#define NAK 0x15  // Negative Acknowledgment - indicates transmission error

// Provide the Win32 memory helpers (zero, copy, move) on other platforms
#ifndef _WIN32
#define ZeroMemory(p, n) memset((p), 0, (n))
#define CopyMemory(d, s, n) memcpy((d), (s), (n))
#define MoveMemory(d, s, n) memmove((d), (s), (n))
#endif

namespace {
    /// @brief Loads the server settings from IntelliHost.xml.
    ///
    /// The file is read from the current working directory. Every element under the
    /// IntelliHost root must exist and be non-empty, and each value is echoed to stdout.
    ///
    /// @param[out] strError Receives a description of the problem on failure.
    /// @param[out] strServerPort Port the server listens on.
    /// @param[out] strHostName Name of the host.
    /// @param[out] strHostPort Port of the host.
    /// @param[out] strDatabase Database name.
    /// @param[out] strUsername Database user name.
    /// @param[out] strPassword Database password.
    /// @return true on success, false if the file is missing or malformed.
    /// @throws std::bad_alloc if a string cannot be allocated; parse errors are reported through strError instead.
    bool LoadMachineFromConfiguration(std::string& strError, std::string& strServerPort, std::string& strHostName, std::string& strHostPort, std::string& strDatabase, std::string& strUsername, std::string& strPassword)
    {
        // The configuration file is read from the current working directory
        tinyxml2::XMLDocument xmlDocument;
        if (xmlDocument.LoadFile("IntelliHost.xml") != tinyxml2::XML_SUCCESS)
        {
            strError = "unable to load IntelliHost.xml: " + std::string(xmlDocument.ErrorStr());
            return false;
        }

        const tinyxml2::XMLElement* pXmlRoot = xmlDocument.FirstChildElement("IntelliHost");
        if (pXmlRoot == nullptr)
        {
            strError = "IntelliHost.xml is missing the IntelliHost element";
            return false;
        }

        // ServerPort element must exist and have text content
        const tinyxml2::XMLElement* pXmlServerPort = pXmlRoot->FirstChildElement("ServerPort");
        if (pXmlServerPort == nullptr || pXmlServerPort->GetText() == nullptr)
        {
            strError = "IntelliHost.xml must contain non-empty ServerPort element";
            return false;
        }
        strServerPort = std::string(pXmlServerPort->GetText());
        std::cout << "Server port: " << strServerPort << std::endl;

        // HostName element must exist and have text content
        const tinyxml2::XMLElement* pXmlHostName = pXmlRoot->FirstChildElement("HostName");
        if (pXmlHostName == nullptr || pXmlHostName->GetText() == nullptr)
        {
            strError = "IntelliHost.xml must contain non-empty HostName element";
            return false;
        }
        strHostName = std::string(pXmlHostName->GetText());
        std::cout << "HostName: " << strHostName << std::endl;

        // HostPort element must exist and have text content
        const tinyxml2::XMLElement* pXmlHostPort = pXmlRoot->FirstChildElement("HostPort");
        if (pXmlHostPort == nullptr || pXmlHostPort->GetText() == nullptr)
        {
            strError = "IntelliHost.xml must contain non-empty HostPort element";
            return false;
        }
        strHostPort = std::string(pXmlHostPort->GetText());
        std::cout << "HostPort: " << strHostPort << std::endl;

        // Database element must exist and have text content
        const tinyxml2::XMLElement* pXmlDatabase = pXmlRoot->FirstChildElement("Database");
        if (pXmlDatabase == nullptr || pXmlDatabase->GetText() == nullptr)
        {
            strError = "IntelliHost.xml must contain non-empty Database element";
            return false;
        }
        strDatabase = std::string(pXmlDatabase->GetText());
        std::cout << "Database: " << strDatabase << std::endl;

        // Username element must exist and have text content
        const tinyxml2::XMLElement* pXmlUsername = pXmlRoot->FirstChildElement("Username");
        if (pXmlUsername == nullptr || pXmlUsername->GetText() == nullptr)
        {
            strError = "IntelliHost.xml must contain non-empty Username element";
            return false;
        }
        strUsername = std::string(pXmlUsername->GetText());
        std::cout << "Username: " << strUsername << std::endl;

        // Password element must exist and have text content
        const tinyxml2::XMLElement* pXmlPassword = pXmlRoot->FirstChildElement("Password");
        if (pXmlPassword == nullptr || pXmlPassword->GetText() == nullptr)
        {
            strError = "IntelliHost.xml must contain non-empty Password element";
            return false;
        }
        strPassword = std::string(pXmlPassword->GetText());
        std::cout << "Password: " << strPassword << std::endl;

        return true;
    }

	/// @brief Size in bytes of the buffers used to exchange framed packets.
	const int MAX_BUFFER = 0x10000;

	/// @brief Computes the Longitudinal Redundancy Check (XOR of all bytes).
	///
	/// @param buffer The data to checksum.
	/// @param length The number of bytes in buffer.
	/// @return The XOR of every byte in buffer.
	inline unsigned char calcLRC(const unsigned char* buffer, const int length)
	{
		// XOR every byte into the running checksum
		unsigned char nLRC = 0;
		for (int i = 0; i < length; nLRC = nLRC ^ buffer[i], i++);
		return nLRC;
	}

	/// @brief Receives one framed packet using the ENQ/ACK/NAK/EOT handshake.
	///
	/// Packet layout: STX, 2-byte length, payload, ETX, LRC. The packet is acknowledged
	/// with ACK when the LRC matches, otherwise NAK is sent and up to 3 attempts are made.
	///
	/// @param pApplicationSocket The connected socket to read from.
	/// @param pBuffer Receives the packet; must hold at least MAX_BUFFER bytes.
	/// @param[in,out] nLength Receives the number of bytes read.
	/// @param ReceiveENQ true to wait for ENQ first and answer it with ACK.
	/// @param ReceiveEOT true to wait for EOT after the packet.
	/// @return true if a valid packet was received and acknowledged, false otherwise.
	/// @throws Nothing from socket failures: CSocketException is caught, logged and reported as false.
	bool ReadBuffer(CSocketSTL& pApplicationSocket, unsigned char* pBuffer, int& nLength, const bool ReceiveENQ, const bool ReceiveEOT)
	{
		// Verdict sent back to the peer; stays ACK unless a packet fails the LRC check
		char nReturn = ACK;

		try
		{
			// nIndex: bytes in the last read, nCount: number of attempts made
			int nIndex = 0;
			int nCount = 0;
			// Handshake: wait for the sender's ENQ (its last byte) and answer with ACK
			if (ReceiveENQ)
			{
				nLength = MAX_BUFFER;
				if (pApplicationSocket.IsReadible(1000) &&
					((nLength = pApplicationSocket.Receive(pBuffer, nLength)) > 0) &&
					(ENQ == pBuffer[nLength - 1]))
				{
					// TRACE(_T("ENQ Received\n"));
					unsigned char chACK = ACK;
					const int nSize = pApplicationSocket.Send(&chACK, sizeof(chACK));
					if (nSize != 1)
						return false;
					// TRACE(_T("ACK Sent\n"));
				}
				else
					return false;
			}
			// Read the packet; the last byte is the LRC, checked over the payload that follows the 3-byte header
			nLength = 0;
			do {
				// Keep reading while data arrives within 1 second; the LRC covers the payload only,
				// i.e. everything between the 3-byte header and the ETX/LRC trailer
				while (pApplicationSocket.IsReadible(1000) &&
					((nIndex = pApplicationSocket.Receive(pBuffer + nIndex, MAX_BUFFER - nLength)) > 0))
				{
					nLength += nIndex;
					// TRACE(_T("Buffer Received %s\n"), dumpHEX(pBuffer, nLength).c_str());
					nReturn = (pBuffer[nLength - 1] == calcLRC(&pBuffer[3], (nLength - 5))) ? ACK : NAK;
				}
				// Report the verdict; on NAK the sender retransmits and the loop reads again (max 3 attempts)
				const int nSize = pApplicationSocket.Send(&nReturn, sizeof(nReturn));
				if (nSize != 1)
					return false;
				// TRACE(_T("%s Sent\n"), ((ACK == nReturn) ? _T("ACK") : _T("NAK")));
			} while ((ACK != nReturn) && (++nCount < 3));
			// Optional closing handshake: the sender must finish with a single EOT byte
			if (ReceiveEOT)
			{
				unsigned char chEOT = ACK;
				if (pApplicationSocket.IsReadible(1000) &&
					((nLength = pApplicationSocket.Receive(&chEOT, sizeof(chEOT))) > 0) &&
					(EOT == chEOT))
				{
					// TRACE(_T("EOT Received\n"));
				}
				else
					return false;
			}
		}
		// Socket failures are reported to the caller as a plain false
		catch (CSocketException& ex)
		{
			std::string strError;
			ex.GetErrorMessage(strError);
			std::cerr << "ReadBuffer error: " << strError << std::endl;
			return false;
		}
		// TRACE(_T("ReadBuffer: %s\n"), ((ACK == nReturn) ? _T("true") : _T("false")));
		return (ACK == nReturn);
	}

	/// @brief Sends one framed packet using the ENQ/ACK/NAK/EOT handshake.
	///
	/// Wraps the payload as STX, 2-byte length, payload, ETX, LRC and resends it until
	/// the peer answers ACK, up to 3 retries.
	///
	/// @param pApplicationSocket The connected socket to write to.
	/// @param pBuffer The payload to send.
	/// @param nLength The payload size in bytes; must not exceed MAX_BUFFER - 5.
	/// @param SendENQ true to send ENQ first and wait for ACK.
	/// @param SendEOT true to send EOT after the packet.
	/// @return true if the peer acknowledged the packet; false on NAK after all retries,
	/// a missing ACK, a short send/receive or a socket error.
	/// @throws Nothing from socket failures: CSocketException is caught, logged and reported as false.
	bool WriteBuffer(CSocketSTL& pApplicationSocket, const unsigned char* pBuffer, const int nLength, const bool SendENQ, const bool SendEOT)
	{
		// Last answer from the peer (ACK or NAK) and the outgoing packet buffer
		unsigned char nReturn = ACK;
		unsigned char pPacket[MAX_BUFFER] = { 0, };

		try
		{
			// nCount: retransmissions so far
			int nCount = 0;
			// ASSERT(nLength <= (sizeof(pPacket) - 5));
			// Handshake: announce the packet with ENQ and wait for the receiver's ACK
			if (SendENQ && pApplicationSocket.IsWritable(1000))
			{
				unsigned char chENQ = ENQ;
				// TRACE(_T("ENQ Sent\n"));
				const int nSize = pApplicationSocket.Send(&chENQ, sizeof(chENQ));
				if (nSize != 1)
					return false;
				ZeroMemory(pPacket, sizeof(pPacket));
				nCount = MAX_BUFFER;
				if (((nCount = pApplicationSocket.Receive(pPacket, nCount)) > 0) &&
					(ACK == pPacket[nCount - 1]))
				{
					// TRACE(_T("ACK Received\n"));
					nCount = 0;
				}
				else
					return false;
			}
			// Build the packet: STX, length (big-endian), payload, ETX, LRC
			ZeroMemory(pPacket, sizeof(pPacket));
			CopyMemory(&pPacket[3], pBuffer, nLength);
			pPacket[0] = STX;
			pPacket[1] = static_cast<unsigned char>(nLength / 0x100);
			pPacket[2] = static_cast<unsigned char>(nLength % 0x100);
			pPacket[3 + nLength] = ETX;
			pPacket[4 + nLength] = calcLRC(pBuffer, nLength);
			// Retransmit until the peer answers ACK
			do {
				if (pApplicationSocket.Send(pPacket, (5 + nLength)) == (5 + nLength))
				{
					// TRACE(_T("Buffer Sent %s\n"), dumpHEX(pPacket, (5 + nLength)).c_str());
					const int nSize = pApplicationSocket.Receive(&nReturn, sizeof(nReturn));
					if (nSize != 1)
						return false;
					// TRACE(_T("%s Received\n"), ((ACK == nReturn) ? _T("ACK") : _T("NAK")));
				}
			} while ((nReturn != ACK) && (++nCount <= 3));
			// Optional closing handshake: tell the receiver the transmission is over
			if (SendEOT && pApplicationSocket.IsWritable(1000))
			{
				unsigned char chEOT = EOT;
				// TRACE(_T("EOT Sent\n"));
				const int nSize = pApplicationSocket.Send(&chEOT, sizeof(chEOT));
				if (nSize != 1)
					return false;
			}
		}
		// Socket failures are reported to the caller as a plain false
		catch (CSocketException& ex)
		{
			std::string strError;
			ex.GetErrorMessage(strError);
			std::cerr << "WriteBuffer error: " << strError << std::endl;
			return false;
		}
		// TRACE(_T("WriteBuffer: %s\n"), ((ACK == nReturn) ? _T("true") : _T("false")));
		return (ACK == nReturn);
	}

    /// @brief Computes HMAC-SHA256 (RFC 2104).
    ///
    /// @param arrKey The secret key; it must not be longer than the 64-byte SHA-256 block.
    /// @param strMessage The data to authenticate.
    /// @return The 32-byte authentication code.
    std::array<uint8_t, 32> HmacSha256(const std::array<uint8_t, 32>& arrKey, const std::string& strMessage)
    {
        // The key is zero-padded to the block size, then XORed with the inner and outer pads
        constexpr size_t nBlockSize = 64;
        uint8_t arrInnerPad[nBlockSize];
        uint8_t arrOuterPad[nBlockSize];
        for (size_t nIndex = 0; nIndex < nBlockSize; nIndex++)
        {
            const uint8_t chKey = (nIndex < arrKey.size()) ? arrKey[nIndex] : static_cast<uint8_t>(0);
            arrInnerPad[nIndex] = static_cast<uint8_t>(chKey ^ 0x36);
            arrOuterPad[nIndex] = static_cast<uint8_t>(chKey ^ 0x5c);
        }

        // inner = H(innerPad || message)
        SHA256 shaInner;
        shaInner.update(arrInnerPad, nBlockSize);
        shaInner.update(strMessage);
        const std::array<uint8_t, 32> arrInner = shaInner.digest();

        // result = H(outerPad || inner)
        SHA256 shaOuter;
        shaOuter.update(arrOuterPad, nBlockSize);
        shaOuter.update(arrInner.data(), arrInner.size());
        return shaOuter.digest();
    }

    /// @brief Generates the token for a client.
    ///
    /// The token is HMAC-SHA256 keyed with 256 random bits from the operating system's
    /// random source, over the user, machine and date/time. The random key makes the
    /// token impossible to predict from its (guessable) inputs, and the fields are
    /// length-prefixed so that different field splits can never produce the same input.
    ///
    /// @param strUserID The user name sent by the client.
    /// @param strMachineID The machine name sent by the client.
    /// @param strDateTime The UTC date and time sent by the client.
    /// @return A fixed-length token: 64 lowercase hexadecimal characters (256 bits).
    /// @throws std::exception if std::random_device cannot obtain entropy from the OS (not caught here).
    std::string GenerateTokenID(const std::string& strUserID, const std::string& strMachineID, const std::string& strDateTime)
    {
        // Fresh random key for every token; std::random_device draws from the OS entropy source
        std::random_device rdEntropy;
        std::array<uint8_t, 32> arrKey;
        for (size_t nIndex = 0; nIndex < arrKey.size(); nIndex += sizeof(uint32_t))
        {
            const uint32_t nRandom = rdEntropy();
            for (size_t nByte = 0; nByte < sizeof(uint32_t); nByte++)
            {
                arrKey[nIndex + nByte] = static_cast<uint8_t>(nRandom >> (8 * nByte));
            }
        }

        // Unambiguous encoding: "<length>:<value>" for every field
        const std::string strMessage = std::to_string(strUserID.length()) + ":" + strUserID +
            std::to_string(strMachineID.length()) + ":" + strMachineID +
            std::to_string(strDateTime.length()) + ":" + strDateTime;
        return SHA256::toString(HmacSha256(arrKey, strMessage));
    }

	/// @brief Inserts a new token row for a user.
	///
	/// @param pDatabase An open database connection.
	/// @param strUserID The user name.
	/// @param strComputerID The machine name.
	/// @param strTokenID The token to store.
	/// @return true if the statement ran (or the connection is closed); false if the
	/// insert failed, e.g. because the user already has a row.
	/// @throws Nothing: CMysqlException is caught and reported as false.
	bool InsertToken(const CMySQL_Database& pDatabase, const std::string& strUserID, const std::string& strComputerID, const std::string& strTokenID)
	{
		try
		{
			std::vector<std::string> strResult;
			// last_updated is stamped by the server clock
			// Values travel as query attributes, so they are never spliced into the SQL text
			unsigned long nUserLen = static_cast<unsigned long>(strUserID.length());
			unsigned long nComputerLen = static_cast<unsigned long>(strComputerID.length());
			unsigned long nTokenLen = static_cast<unsigned long>(strTokenID.length());
			MYSQL_BIND pBind[3] = {};
			pBind[0].buffer_type = MYSQL_TYPE_STRING;
			pBind[0].buffer = const_cast<char*>(strUserID.c_str());
			pBind[0].buffer_length = nUserLen;
			pBind[0].length = &nUserLen;
			pBind[1].buffer_type = MYSQL_TYPE_STRING;
			pBind[1].buffer = const_cast<char*>(strComputerID.c_str());
			pBind[1].buffer_length = nComputerLen;
			pBind[1].length = &nComputerLen;
			pBind[2].buffer_type = MYSQL_TYPE_STRING;
			pBind[2].buffer = const_cast<char*>(strTokenID.c_str());
			pBind[2].buffer_length = nTokenLen;
			pBind[2].length = &nTokenLen;
			const char* strName[3] = { "user_id", "computer_id", "token" };
			const unsigned int nParamCount = 3;
			const std::string strQuery = "INSERT INTO `username` (`user_id`, `computer_id`, `last_updated`, `token`) VALUES (mysql_query_attribute_string('user_id'), mysql_query_attribute_string('computer_id'), NOW(), mysql_query_attribute_string('token'));";
			if (pDatabase.ExecuteStatement(strQuery, nParamCount, pBind, strName, strResult))
				return true;
		}
		// A failed insert (e.g. duplicate user_id) is not fatal: the caller falls back to UpdateToken
		catch (CMySQL_Exception& ex)
		{
			std::string strError;
			ex.GetErrorMessage(strError);
			std::cerr << "MySQL Error: " << strError << std::endl;
			return false;
		}
		return false;
	}

	/// @brief Replaces the machine and token stored for an existing user.
	///
	/// @param pDatabase An open database connection.
	/// @param strUserID The user whose row is updated.
	/// @param strComputerID The new machine name.
	/// @param strTokenID The new token.
	/// @return true if the statement ran (or the connection is closed); false on a database error.
	/// @throws Nothing: CMysqlException is caught and reported as false.
	bool UpdateToken(const CMySQL_Database& pDatabase, const std::string& strUserID, const std::string& strComputerID, const std::string& strTokenID)
	{
		try
		{
			std::vector<std::string> strResult;
			// The row is located by user_id; last_updated is not touched here
			// Values travel as query attributes, so they are never spliced into the SQL text
			unsigned long nUserLen = static_cast<unsigned long>(strUserID.length());
			unsigned long nComputerLen = static_cast<unsigned long>(strComputerID.length());
			unsigned long nTokenLen = static_cast<unsigned long>(strTokenID.length());
			MYSQL_BIND pBind[3] = {};
			pBind[0].buffer_type = MYSQL_TYPE_STRING;
			pBind[0].buffer = const_cast<char*>(strUserID.c_str());
			pBind[0].buffer_length = nUserLen;
			pBind[0].length = &nUserLen;
			pBind[1].buffer_type = MYSQL_TYPE_STRING;
			pBind[1].buffer = const_cast<char*>(strComputerID.c_str());
			pBind[1].buffer_length = nComputerLen;
			pBind[1].length = &nComputerLen;
			pBind[2].buffer_type = MYSQL_TYPE_STRING;
			pBind[2].buffer = const_cast<char*>(strTokenID.c_str());
			pBind[2].buffer_length = nTokenLen;
			pBind[2].length = &nTokenLen;
			const char* strName[3] = { "user_id", "computer_id", "token" };
			const unsigned int nParamCount = 3;
			const std::string strQuery = "UPDATE `username` SET `computer_id` = mysql_query_attribute_string('computer_id'), `last_updated` = NOW(), `token` = mysql_query_attribute_string('token') WHERE `user_id` = mysql_query_attribute_string('user_id');";
			if (pDatabase.ExecuteStatement(strQuery, nParamCount, pBind, strName, strResult))
				return true;
		}
		// A database error (e.g. unknown user or lost connection) is reported as false
		catch (CMySQL_Exception& ex)
		{
			std::string strError;
			ex.GetErrorMessage(strError);
			std::cerr << "MySQL Error: " << strError << std::endl;
			return false;
		}
		return false;
	}

	/// @brief Persists a token for a user, creating or updating the row as needed.
	///
	/// Opens its own connection from the g_str* settings, tries an INSERT first and
	/// falls back to an UPDATE when the insert fails (user already exists).
	///
	/// @param strUserID The user name.
	/// @param strComputerID The machine name.
	/// @param strTokenID The token to store.
	/// @return true on success; false if both the insert and the update fail or the
	/// database connection cannot be established.
	/// @throws Nothing: CMysqlException is caught, logged and reported as false.
	bool WriteToken(const std::string& strUserID, const std::string& strComputerID, const std::string& strTokenID)
	{
		try
		{
			// Connect with the settings loaded from IntelliHost.xml; the connection closes when pDatabase goes out of scope
			CMySQL_Database pDatabase;
			if (pDatabase.Connect(g_strHostName, g_strHostPort, g_strUsername, g_strPassword, g_strDatabase))
			{
				// Insert for a new user; otherwise update the existing row
				if (!InsertToken(pDatabase, strUserID, strComputerID, strTokenID))
					if (!UpdateToken(pDatabase, strUserID, strComputerID, strTokenID))
						return false;
				return true;
			}
		}
		// Database failures are logged and reported as false
		catch (CMySQL_Exception& ex)
		{
			std::string strError;
			ex.GetErrorMessage(strError);
			std::cerr << "MySQL Error: " << strError << std::endl;
			return false;
		}
		return false;
	}

    /// @brief Number of client connections currently being served.
    std::atomic<int> g_nActiveClients{0};

    /// @brief Serves a single client connection.
    ///
    /// Runs on its own thread and owns the socket, which is closed when the client
    /// disconnects or a socket error occurs. The conversation is a sequence of framed
    /// packets, each acknowledged with ENQ/ACK:
    ///   1. client sends "IntelliHost" (protocol identifier), server replies "OK";
    ///   2. client sends the command "GenerateToken", server replies "OK";
    ///   3. client sends UserID, MachineID and DateTime;
    ///   4. server replies with a 64-character TokenID (see GenerateTokenID).
    /// The sequence stops silently at the first step that fails.
    ///
    /// @param pSocket The accepted connection; ownership is transferred to this function.
    /// @throws std::exception any non-socket exception (e.g. from GenerateTokenID) is not caught
    /// and, on a detached thread, terminates the process; CSocketException is caught and logged.
    void HandleClient(std::unique_ptr<CSocketSTL> pSocket)
    {
        // Alias for readability; pSocket keeps ownership and closes the socket when this function returns
        CSocketSTL& objSocket = *pSocket;
        // Track the connection for the lifetime of this session; decremented at the end of the function
        ++g_nActiveClients;
        // Peer address is kept outside the try block so the disconnect can be logged after an error
        CSocketSTL::String strPeerAddress;
        UINT nPeerPort = 0;
        try
        {
            objSocket.GetPeerName(strPeerAddress, nPeerPort);
            std::cout << "Client connected: " << std::string(strPeerAddress.begin(), strPeerAddress.end()) << ":" << nPeerPort << std::endl;

        	// Receive the first packet, which must carry the "IntelliHost" protocol identifier
        	unsigned char pBuffer[MAX_BUFFER] = { 0, };
        	// nLength: capacity going in, bytes received coming out; clear the buffer before each read
        	int nLength = sizeof(pBuffer);
        	ZeroMemory(pBuffer, sizeof(pBuffer));
        	if (ReadBuffer(objSocket, pBuffer, nLength, true, false))
        	{
        		// The payload starts after the STX and 2-byte length header
        		const std::string strProtocol = reinterpret_cast<char *>(&pBuffer[3]);
        		if (strProtocol == "IntelliHost")
        		{
        			// Acknowledge the protocol; the terminating null is sent too
        			const std::string strOK = "OK";
        			nLength = static_cast<int>(strOK.length()) + 1;
        			// Step 1 done: confirm the protocol, then wait for the command packet
        			if (WriteBuffer(objSocket, reinterpret_cast<const unsigned char *>(strOK.c_str()), nLength, true, false))
        			{
        				std::cout << "Protocol acknowledged!" << std::endl;

        				nLength = sizeof(pBuffer);
        				ZeroMemory(pBuffer, sizeof(pBuffer));
        				if (ReadBuffer(objSocket, pBuffer, nLength, true, false))
        				{
        					// Next packet: the command to execute
        					const std::string strCommand = reinterpret_cast<char *>(&pBuffer[3]);
        					if (strCommand == "GenerateToken")
        					{
        						nLength = static_cast<int>(strOK.length()) + 1;
        						// Step 2 done: confirm the command before the client sends its data
        						if (WriteBuffer(objSocket, reinterpret_cast<const unsigned char *>(strOK.c_str()), nLength, true, false))
        						{
        							std::cout << "Command received: GenerateToken!" << std::endl;

        							nLength = sizeof(pBuffer);
        							ZeroMemory(pBuffer, sizeof(pBuffer));
        							if (ReadBuffer(objSocket, pBuffer, nLength, true, false))
        							{
        								// The next three packets are the token components: user, machine and UTC time
        								const std::string strUserID = reinterpret_cast<char *>(&pBuffer[3]);
 										std::cout << "UserID: " << strUserID << std::endl;

        								nLength = sizeof(pBuffer);
        								ZeroMemory(pBuffer, sizeof(pBuffer));
        								if (ReadBuffer(objSocket, pBuffer, nLength, true, false))
        								{
        									const std::string strMachineID = reinterpret_cast<char *>(&pBuffer[3]);
 											std::cout << "MachineID: " << strMachineID << std::endl;

        									nLength = sizeof(pBuffer);
        									ZeroMemory(pBuffer, sizeof(pBuffer));
        									if (ReadBuffer(objSocket, pBuffer, nLength, true, false))
        									{
        										const std::string strDateTime = reinterpret_cast<char *>(&pBuffer[3]);
        										std::cout << "DateTime: " << strDateTime << std::endl;

        										// Strong 64-character token: HMAC-SHA256 with a random key over user, machine and time
        										std::string strTokenID = GenerateTokenID(strUserID, strMachineID, strDateTime);
        										if (strTokenID.empty() || !WriteToken(strUserID, strMachineID, strTokenID))
        										{
        											// Persisting failed: overwrite the token with '#' so a token that was never stored is not usable
        											std::fill_n(strTokenID.begin(), strTokenID.length(), '#');
        											std::cerr << "Failed to write token to database" << std::endl;
        										}

        										// Send the token back to the client
        										nLength = static_cast<int>(strTokenID.length()) + 1;
        										// The reply also ends the exchange, so EOT is sent after it
        										if (WriteBuffer(objSocket, reinterpret_cast<const unsigned char *>(strTokenID.c_str()), nLength, true, true))
        										{
        											std::cout << "TokenID: " << strTokenID << std::endl;
        										}
        									}
        								}
       								}
        						}
        					}
        					// Unknown command: tell the client with an ERROR packet (best effort, result ignored)
        					else
        					{
        						const std::string strERROR = "Error: Unknown command";
        						nLength = static_cast<int>(strERROR.length()) + 1;
        						WriteBuffer(objSocket, reinterpret_cast<const unsigned char *>(strERROR.c_str()), nLength, true, false);
        					}
        				}
        			}
        		}
        		// Unknown protocol identifier: reject the client with an ERROR packet (best effort, result ignored)
        		else
        		{
        			const std::string strERROR = "Error: Unknown protocol identifier";
        			nLength = static_cast<int>(strERROR.length()) + 1;
        			WriteBuffer(objSocket, reinterpret_cast<const unsigned char *>(strERROR.c_str()), nLength, true, false);
        		}
        	}
        }
        catch (const CSocketException& ex)
        {
            std::string strError;
            ex.GetErrorMessage(strError);
            // Any socket failure ends this client's session only; other client threads keep running
            std::cerr << "Server Error: " << strError << std::endl;
        }
        // Close explicitly so the disconnect is logged only after the socket is released
        objSocket.Close();
        std::cout << "Client disconnected: " << std::string(strPeerAddress.begin(), strPeerAddress.end()) << ":" << nPeerPort << std::endl;
        --g_nActiveClients;
    }
}

/// @brief Program entry point.
///
/// Loads IntelliHost.xml, listens on the configured ServerPort and serves every
/// accepted connection on its own detached thread. Runs until the process is killed.
///
/// @param nArgc The number of arguments (unused).
/// @param ppszArgv The argument vector (unused).
/// @return EXIT_FAILURE on a configuration or socket error.
/// @throws Nothing: CSocketException and std::exception (e.g. std::invalid_argument or
/// std::out_of_range from std::stoul for a bad ServerPort) are caught and turned into EXIT_FAILURE.
int main(const int /* nArgc */, char* /* ppszArgv */[])
{
    // Read the settings into the globals shared with the client threads; abort if any is missing
    std::string strError;
    if (!LoadMachineFromConfiguration(strError, g_strServerPort, g_strHostName, g_strHostPort, g_strDatabase, g_strUsername, g_strPassword))
    {
        std::cerr << "error: " << strError << std::endl;
        return EXIT_FAILURE;
    }

    try
    {
        // std::stoul throws when the port is not numeric or out of range
        const unsigned long nServerPort = std::stoul(g_strServerPort);

        // Listening socket: binds to the wildcard IPv4 address on the server port
        CSocketSTL objListener;
        objListener.CreateAndBind(static_cast<UINT>(nServerPort), SOCK_STREAM, AF_INET);
        objListener.Listen(SOMAXCONN);
        std::cout << "Listening on port " << nServerPort << "..." << std::endl;

        // Each accepted connection is served by its own detached thread
        while (true)
        {
            auto objSocket = std::make_unique<CSocketSTL>();
            try
            {
                objListener.Accept(*objSocket);
            }
            // A failed accept must not stop the server
            catch (const CSocketException& ex)
            {
                std::string strAcceptError;
                ex.GetErrorMessage(strAcceptError);
                std::cerr << "Accept Error: " << strAcceptError << std::endl;
                continue;
            }
            std::thread(HandleClient, std::move(objSocket)).detach();
        }
    }
    catch (const CSocketException& ex)
    {
        std::string strSocketError;
        ex.GetErrorMessage(strSocketError);
        std::cerr << "Server Error: " << strSocketError << std::endl;
        return EXIT_FAILURE;
    }
    catch (const std::exception& ex)
    {
        std::cerr << "Error: invalid ServerPort: " << ex.what() << std::endl;
        return EXIT_FAILURE;
    }
}
