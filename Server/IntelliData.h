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
 * @file IntelliData.h
 * @brief Declaration of CDatabaseSTL, a thin MySQL/MariaDB connection wrapper.
 */

#ifndef INTELLIDATA_H
#define INTELLIDATA_H

#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#endif

#include <mysql.h>

#include <cstdlib>
#include <iostream>
#include <string>

/**
 * @brief Exception type carrying a MySQL/MariaDB error code.
 */
class CMysqlException : public std::exception
{
public:
    // Constructors / Destructors

    /**
     * @brief Creates an exception for the given error code.
     * @param nError MySQL error code (e.g. from mysql_errno()).
     */
    CMysqlException(int nError) noexcept;

    // Methods

    /**
     * @brief Retrieves the last error message reported by the client library.
     *
     * @param strError    Receives the error message text.
     * @param pConnection Connection to query; nullptr is passed through to mysql_error().
     * @return Always true.
     */
    static bool GetErrorMessage(std::string& strError, MYSQL* pConnection = nullptr);

    // Data members
    int _nError; ///< MySQL error code associated with this exception.
};

/**
 * @brief Thin RAII wrapper around a single MySQL/MariaDB client connection.
 *
 * The connection is released automatically on destruction. Instances own a raw
 * MYSQL handle, so they are not safe to share between threads without
 * external synchronization.
 */
class CDatabaseSTL {
public:
    // Constructors / Destructors

    /** @brief Creates a disconnected database object. */
    CDatabaseSTL() noexcept;

    /** @brief Closes the connection, if any. */
    ~CDatabaseSTL() noexcept;

    /** @brief Closes the connection (if open) and resets the connected state. Safe to call repeatedly. */
    void Close() noexcept;

	// Attributes

    /** @return true if a connection was successfully established and not yet closed. */
    [[nodiscard]] bool IsConnected() const noexcept;

    /**
     * @brief Queries the server version using "SELECT VERSION()".
     *
     * Also prints the server and client library versions to std::cout.
     * Returns an empty string (and logs an error) if not connected.
     *
     * @return The server version string, or an empty string if the query failed.
     */
    [[nodiscard]] std::string GetVersion() const noexcept;

    // Methods

    /**
     * @brief Opens a connection to a MySQL/MariaDB server.
     *
     * Errors are reported on std::cerr; on failure the object is left disconnected.
     *
     * @param strHostName Server host name or IP address.
     * @param strHostPort Server TCP port as a decimal string (must be numeric).
     * @param strUser     User name used to authenticate.
     * @param strPassword Password used to authenticate.
     * @param strDatabase Default database (schema) to select.
     * @return true on success, false if initialization or connection failed.
     */
    bool Connect(const std::string& strHostName, const std::string& strHostPort, const std::string& strUser, const std::string& strPassword, const std::string& strDatabase) noexcept;

protected:
    // Member variables
    MYSQL* _pConnection;  ///< Native client handle; nullptr when not allocated.
    bool _bIsConnected;   ///< true only after a successful Connect().
    std::string _strVersion; ///< Server version cached by Connect(); empty if unknown.
};

#endif // INTELLIDATA_H
