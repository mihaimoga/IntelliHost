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
CMySQL_Exception::CMySQL_Exception(MYSQL* pConnection) noexcept
{
    // Capture the message now: the connection may be closed before it is read
    if (pConnection != nullptr)
    {
        _strError = mysql_error(pConnection);
    }
}

/** @copydoc CMysqlException::GetErrorMessage() */
bool CMySQL_Exception::GetErrorMessage(std::string& strError) const {
    // Hand back the message captured in the constructor (empty if none)
    strError = _strError;
    return true;
}

/** @copydoc CDatabaseSTL::CDatabaseSTL() */
CMySQL_Database::CMySQL_Database() noexcept
{
    // Start disconnected with no native handle allocated
    m_pConnection = nullptr;
    m_bIsConnected = false;
}

/** @copydoc CDatabaseSTL::~CMySQL_Database() */
CMySQL_Database::~CMySQL_Database() noexcept
{
    // Ensure the native handle is never leaked
    Close();
}

/** @copydoc CDatabaseSTL::Close() */
void CMySQL_Database::Close() noexcept
{
    // Only release the handle if one was allocated; this makes repeated calls safe
    if (m_pConnection != nullptr) {
        mysql_close(m_pConnection);
        std::cout << "Disconnected from MySQL database" << std::endl;
        m_pConnection = nullptr;
        m_bIsConnected = false;
    }
}

/** @copydoc CDatabaseSTL::IsConnected() */
bool CMySQL_Database::IsConnected() const noexcept
{
    // Cheap accessor: no server round trip is performed
    return m_bIsConnected;
}

/** @copydoc CDatabaseSTL::GetVersion() */
std::string CMySQL_Database::GetVersion() const noexcept
{
    std::string strVersion; // Stays empty if the query fails or we are not connected
    if (m_bIsConnected)
    {
        // Ask the server for its version; errors are reported but not thrown
        if (mysql_query(m_pConnection, "SELECT VERSION()") != 0)
        {
            std::cerr << "MySQL Error: " << mysql_error(m_pConnection) << std::endl;
        }
        // Fetch the full result set from the server into client memory
        else if (MYSQL_RES* pResult = mysql_store_result(m_pConnection))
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
            std::cerr << "MySQL Error: " << mysql_error(m_pConnection) << std::endl;
        }
    }

    // Client library version is available even if the query failed
    std::cout << "Client version: " << mysql_get_client_info() << std::endl;
    return strVersion;
}

/**
 * @copydoc CDatabaseSTL::Connect()
 * @note std::stoi may throw on an invalid port; the exception propagates to the caller.
 */
bool CMySQL_Database::Connect(const std::string &strHostName, const std::string &strHostPort, const std::string &strUser, const std::string &strPassword, const std::string &strDatabase)
{
    // Allocate and initialize the native MYSQL handle
    if ((m_pConnection = mysql_init(nullptr)) == nullptr)
    {
        std::cerr << "MySQL Error: mysql_init failed" << std::endl;
        return false;
    }
    // Perform the actual connection (no unix socket, no client flags)
    if (mysql_real_connect(m_pConnection, strHostName.c_str(), strUser.c_str(), strPassword.c_str(),
            strDatabase.c_str(), static_cast<unsigned int>(std::stoi(strHostPort)), nullptr, 0) == nullptr)
    {
        // Throw by value: the exception copies the message before the handle can be released.
        // Note: _pConnection is left allocated; Close() (or the destructor) must free it.
        throw CMySQL_Exception(m_pConnection);
    }
    std::cout << "Connected to MySQL database " << strHostName << ":" << strHostPort << "/" << strDatabase << std::endl;
    m_bIsConnected = true;

    // Cache the server version for later use
    m_strVersion = GetVersion();

    // Report the connection state to the caller
    return m_bIsConnected;
}

/** @copydoc CDatabaseSTL::ExecuteStatement() */
bool CMySQL_Database::ExecuteStatement(const std::string &strQuery) const
{
    // Stays false when not connected, so the caller can tell nothing was executed
    bool bExecuteStatement = false;
    if (m_bIsConnected)
    {
        std::cout << "Executing query: " << strQuery << std::endl;
        bExecuteStatement = (mysql_query(m_pConnection, strQuery.c_str()) == 0);
        // Surface server-side errors as exceptions rather than a silent false
        if (!bExecuteStatement)
            throw CMySQL_Exception(m_pConnection);
    }
    return bExecuteStatement;
}
