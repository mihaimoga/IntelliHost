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
 * @file IntelliData.cpp
 * @brief Implementation of CDatabaseSTL, a thin MySQL/MariaDB connection wrapper.
 */

#include "IntelliData.h"


/** @copydoc CMysqlException::CMysqlException(MYSQL*) */
CMysqlException::CMysqlException(MYSQL* pConnection) noexcept
{
    // Capture the message now: the connection may be closed before it is read
    if (pConnection != nullptr)
    {
        _strError = mysql_error(pConnection);
    }
}

/** @copydoc CMysqlException::GetErrorMessage() */
bool CMysqlException::GetErrorMessage(std::string& strError) {
    // Hand back the message captured in the constructor (empty if none)
    strError = _strError;
    return true;
}

/** @copydoc CDatabaseSTL::CDatabaseSTL() */
CDatabaseSTL::CDatabaseSTL() noexcept
{
    // Start disconnected with no native handle allocated
    _pConnection = nullptr;
    _bIsConnected = false;
}

/** @copydoc CDatabaseSTL::~CDatabaseSTL() */
CDatabaseSTL::~CDatabaseSTL() noexcept
{
    // Ensure the native handle is never leaked
    Close();
}

/** @copydoc CDatabaseSTL::Close() */
void CDatabaseSTL::Close() noexcept
{
    // Only release the handle if one was allocated; this makes repeated calls safe
    if (_pConnection != nullptr) {
        mysql_close(_pConnection);
        std::cout << "Disconnected from MySQL database" << std::endl;
        _pConnection = nullptr;
        _bIsConnected = false;
    }
}

/** @copydoc CDatabaseSTL::IsConnected() */
bool CDatabaseSTL::IsConnected() const noexcept
{
    // Cheap accessor: no server round trip is performed
    return _bIsConnected;
}

/** @copydoc CDatabaseSTL::GetVersion() */
std::string CDatabaseSTL::GetVersion() const noexcept
{
    std::string strVersion; // Stays empty if the query fails or we are not connected
    if (_bIsConnected)
    {
        // Ask the server for its version; errors are reported but not thrown
        if (mysql_query(_pConnection, "SELECT VERSION()") != 0)
        {
            std::cerr << "MySQL Error: " << mysql_error(_pConnection) << std::endl;
        }
        // Fetch the full result set from the server into client memory
        else if (MYSQL_RES* pResult = mysql_store_result(_pConnection))
        {
            while (MYSQL_ROW pRow = mysql_fetch_row(pResult))
            {
                // A NULL column is shown as the literal "NULL"
                strVersion = pRow[0] ? pRow[0] : "NULL";
                std::cout << "Server version: " << strVersion << std::endl;
            }
            mysql_free_result(pResult); // Result sets must always be freed
        }
        else
        {
            // mysql_store_result returned NULL: error or statement without result set
            std::cerr << "MySQL Error: " << mysql_error(_pConnection) << std::endl;
        }
    }

    // Client library version is available even if the query failed
    std::cout << "Client version: " << mysql_get_client_info() << std::endl;
    return strVersion;
}

/**
 * @copydoc CDatabaseSTL::Connect()
 * @note std::stoi throws on a non-numeric port; since this function is noexcept,
 *       that would call std::terminate, so callers must pass a valid port.
 */
bool CDatabaseSTL::Connect(const std::string &strHostName, const std::string &strHostPort, const std::string &strUser, const std::string &strPassword, const std::string &strDatabase) noexcept
{
    // Allocate and initialize the native MYSQL handle
    if ((_pConnection = mysql_init(nullptr)) == nullptr)
    {
        std::cerr << "MySQL Error: mysql_init failed" << std::endl;
        return false;
    }
    // Perform the actual connection (no unix socket, no client flags)
    if (mysql_real_connect(_pConnection, strHostName.c_str(), strUser.c_str(), strPassword.c_str(),
            strDatabase.c_str(), static_cast<unsigned int>(std::stoi(strHostPort)), nullptr, 0) == nullptr)
    {
        std::cerr << "MySQL Error: " << mysql_error(_pConnection) << std::endl;
        Close(); // Free the handle so the object stays in a clean disconnected state
        return false;
    }
    std::cout << "Connected to MySQL database " << strHostName << ":" << strHostPort << "/" << strDatabase << std::endl;
    _bIsConnected = true;

    // Cache the server version for later use
    _strVersion = GetVersion();

    // Report the connection state to the caller
    return _bIsConnected;
}
