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
 * @brief Implementation of CMySQL_Exception and CMySQL_Database, thin MySQL/MariaDB wrappers.
 */

#include "IntelliData.h"


/** @copydoc CMySQL_Exception::CMySQL_Exception(MYSQL*) */
CMySQL_Exception::CMySQL_Exception(MYSQL* pConnection) noexcept
{
    // Capture the message now: the connection may be closed before it is read
    if (pConnection != nullptr)
    {
        _strError = mysql_error(pConnection);
    }
}

/** @copydoc CMySQL_Exception::GetErrorMessage() */
bool CMySQL_Exception::GetErrorMessage(std::string& strError) const {
    // Hand back the message captured in the constructor (empty if none)
    strError = _strError;
    return true;
}

/** @copydoc CMySQL_Database::CMySQL_Database() */
CMySQL_Database::CMySQL_Database() noexcept
{
    // Start disconnected with no native handle allocated
    m_pConnection = nullptr;
    m_pStatement = nullptr;
    m_bIsConnected = false;
}

/** @copydoc CMySQL_Database::~CMySQL_Database() */
CMySQL_Database::~CMySQL_Database() noexcept
{
    // Ensure the native handle is never leaked
    Close();
}

/** @copydoc CMySQL_Database::Close() */
void CMySQL_Database::Close() noexcept
{
    std::lock_guard<std::recursive_mutex> lock(m_pMutex);
    // Only release the handle if one was allocated; this makes repeated calls safe
    if (m_pConnection != nullptr) {
        mysql_close(m_pConnection);
        std::cout << "Disconnected from MySQL database" << std::endl;
        m_pConnection = nullptr;
        m_bIsConnected = false;
    }
}

/** @copydoc CMySQL_Database::IsConnected() */
bool CMySQL_Database::IsConnected() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(m_pMutex);
    // Cheap accessor: no server round trip is performed
    return m_bIsConnected;
}

/** @copydoc CMySQL_Database::GetVersion() */
std::string CMySQL_Database::GetVersion() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(m_pMutex);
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

/** @copydoc CMySQL_Database::SetAutoCommit() */
bool CMySQL_Database::SetAutoCommit(bool autoCommit) const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(m_pMutex);
    // Guard against a missing connection: the native handle may be null or closed
    if (m_bIsConnected)
    {
        if (autoCommit)
        {
            // Flush any open transaction so no work is lost when switching modes
            mysql_commit(m_pConnection);
            return (mysql_autocommit(m_pConnection, 1) == 0);
        }
        // Manual mode: caller is responsible for committing or rolling back
        return (mysql_autocommit(m_pConnection, 0) == 0);
    }
    // Not connected: nothing to change
    return false;
}

/** @copydoc CMySQL_Database::Commit() */
void CMySQL_Database::Commit() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(m_pMutex);
    // Only talk to the server when a connection exists
    if (m_bIsConnected)
    {
        // mysql_commit returns non-zero on failure; report instead of throwing (noexcept)
        if (mysql_commit(m_pConnection) != 0)
        {
            std::cerr << "MySQL Error: " << mysql_error(m_pConnection) << std::endl;
        }
    }
}

/** @copydoc CMySQL_Database::Rollback() */
void CMySQL_Database::Rollback() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(m_pMutex);
    // Only talk to the server when a connection exists
    if (m_bIsConnected)
    {
        // mysql_rollback returns non-zero on failure; report instead of throwing (noexcept)
        if (mysql_rollback(m_pConnection) != 0)
        {
            std::cerr << "MySQL Error: " << mysql_error(m_pConnection) << std::endl;
        }
    }
}

/**
 * @copydoc CMySQL_Database::Connect()
 * @note std::stoi may throw on an invalid port; the exception propagates to the caller.
 */
bool CMySQL_Database::Connect(const std::string &strHostName, const std::string &strHostPort, const std::string &strUser, const std::string &strPassword, const std::string &strDatabase)
{
    std::lock_guard<std::recursive_mutex> lock(m_pMutex);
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
        // Note: m_pConnection is left allocated; Close() (or the destructor) must free it.
        throw CMySQL_Exception(m_pConnection);
    }
    std::cout << "Connected to MySQL database " << strHostName << ":" << strHostPort << "/" << strDatabase << std::endl;
    m_bIsConnected = true;

    // Cache the server version for later use
    m_strVersion = GetVersion();

    // Default to autocommit mode; the result of enabling it is the overall result
    return SetAutoCommit(true);
}

/**
 * @brief Collects every column of every row of every result set (row-major).
 * @param pConnection Open connection with pending results.
 * @param strResult   Cleared first, then receives the values; NULL columns become empty strings.
 */
static void FetchAllResults(MYSQL* pConnection, std::vector<std::string>& strResult)
{
    // Discard any previous content so only this call's results are returned
    strResult.clear();
    do
    {
        // nullptr for statements without a result set
        if (MYSQL_RES* pResult = mysql_store_result(pConnection))
        {
            const unsigned int nColumns = mysql_num_fields(pResult);
            while (const MYSQL_ROW pRow = mysql_fetch_row(pResult))
            {
                // Flatten each row; NULL values are stored as empty strings
                for (unsigned int nColumn = 0; nColumn < nColumns; nColumn++)
                    strResult.emplace_back(pRow[nColumn] != nullptr ? pRow[nColumn] : "");
            }
            mysql_free_result(pResult);
        }
    } while (mysql_next_result(pConnection) == 0); // 0 means another result is available
}

/** @copydoc CMySQL_Database::Execute(const std::string&, std::vector<std::string>&) const */
bool CMySQL_Database::Execute(const std::string &strQuery, std::vector<std::string>& strResult) const
{
    std::lock_guard<std::recursive_mutex> lock(m_pMutex);
    // Stays false when not connected, so the caller can tell nothing was executed
    bool bExecuteStatement = false;
    if (m_bIsConnected)
    {
        std::cout << "Executing query: " << strQuery << std::endl;
        // mysql_query returns 0 on success
        bExecuteStatement = (mysql_query(m_pConnection, strQuery.c_str()) == 0);
        // Surface server-side errors as exceptions rather than a silent false
        if (!bExecuteStatement)
            throw CMySQL_Exception(m_pConnection);

        // Report how many rows the statement changed
        std::cout << mysql_affected_rows(m_pConnection) << " affected row(s)"  << std::endl;

        // Gather all result sets produced by the statement
        FetchAllResults(m_pConnection, strResult);
    }
    return bExecuteStatement;
}

/** @copydoc CMySQL_Database::Execute(const std::string&, const unsigned int&, MYSQL_BIND*, const char**, std::vector<std::string>&) const */
bool CMySQL_Database::Execute(const std::string &strQuery, const unsigned int &nParamCount, MYSQL_BIND *pParamBind, const char **strParamName, std::vector<std::string> &strResult) const
{
    std::lock_guard<std::recursive_mutex> lock(m_pMutex);
    // Stays false when not connected, so the caller can tell nothing was executed
    bool bExecuteStatement = false;
    if (m_bIsConnected)
    {
        if (nParamCount > 0)
        {
            // Attach the query attributes before the statement is sent
            bExecuteStatement = (mysql_bind_param(m_pConnection, nParamCount, pParamBind, strParamName) == 0);
            if (!bExecuteStatement)
                throw CMySQL_Exception(m_pConnection);
        }

        std::cout << "Executing query: " << strQuery << std::endl;
        // Send the query using its explicit length (binary safe)
        bExecuteStatement = (mysql_real_query(m_pConnection, strQuery.c_str(), strQuery.length()) == 0);
        if (!bExecuteStatement)
            throw CMySQL_Exception(m_pConnection);

        // Report how many rows the statement changed
        std::cout << mysql_affected_rows(m_pConnection) << " affected row(s)"  << std::endl;

        // Gather all result sets produced by the statement
        FetchAllResults(m_pConnection, strResult);
    }
    return bExecuteStatement;
}

/** @copydoc CMySQL_Database::Execute(const std::string&, const unsigned int&, MYSQL_BIND*, const char**, std::vector<std::string>&, const std::function<bool()>&, const std::function<bool()>&) */
bool CMySQL_Database::Execute(const std::string& strStatement, const unsigned int& nParamCount, MYSQL_BIND* pParamBind, const char** strParamName, std::vector<std::string>& /*strResult*/,
    const std::function<bool()> &pfnBeforeCallback,
    const std::function<bool()> &pfnAfterCallback)
{
    std::lock_guard<std::recursive_mutex> lock(m_pMutex);
    // Stays false when not connected, so the caller can tell nothing was executed
    bool bExecuteStatement = false;
    if (m_bIsConnected)
    {
        // Returns nullptr on out-of-memory; the caller sees that as false
        m_pStatement = mysql_stmt_init(m_pConnection);
        bExecuteStatement = (m_pStatement != nullptr);

        if (m_pStatement != nullptr)
        {
            // Explicit length keeps the call binary safe
            bExecuteStatement = (mysql_stmt_prepare(m_pStatement, strStatement.c_str(), strStatement.length()) == 0);
            if (bExecuteStatement)
            {
                std::cout << mysql_stmt_param_count(m_pStatement) << " total parameter(s)" << std::endl;
                if ((nParamCount > 0) && (pfnBeforeCallback != nullptr))
                {
                    // The callback lets the caller refill the bound buffers before each bind
                    while (pfnBeforeCallback() && bExecuteStatement)
                    {
                        // Bind by name; returns 0 on success
                        bExecuteStatement = (mysql_stmt_bind_named_param(m_pStatement, pParamBind, nParamCount, strParamName) == 0);
                        if (bExecuteStatement)
                        {
                            std::cout << "Parameters bound successfully" << std::endl;
                            // Run the prepared statement with the currently bound parameters
                            bExecuteStatement = (mysql_stmt_execute(m_pStatement) == 0);
                            if (bExecuteStatement)
                            {
                                std::cout << mysql_stmt_affected_rows(m_pStatement) << " total affected row(s)" << std::endl;
                                // Optional hook for post-execution work (e.g. reading generated ids)
                                if ((pfnAfterCallback != nullptr) && pfnAfterCallback())
                                {
                                    std::cout << "Callback executed successfully" << std::endl;
                                }
                            }
                            else
                            {
                                std::cerr << "Failed to execute statement: " << mysql_stmt_error(m_pStatement) << std::endl;
                            }
                        }
                        else
                        {
                            std::cerr << "Failed to bind parameters: " << mysql_stmt_error(m_pStatement) << std::endl;
                        }
                    }
                }
            }
            else
            {
                std::cerr << "Failed to prepare statement: " << mysql_stmt_error(m_pStatement) << std::endl;
            }
        }

        if (m_pStatement != nullptr)
        {
            // Always release the handle; its close status is ignored so the
            // prepare/bind/execute result above is what the caller receives
            mysql_stmt_close(m_pStatement);
            m_pStatement = nullptr;
        }
    }

    return bExecuteStatement;
}
