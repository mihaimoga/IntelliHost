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
 * @brief Declaration of CMySQL_Exception and CMySQL_Database, thin MySQL/MariaDB connection wrapper.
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
#include <mutex>
#include <string>
#include <vector>
#include <functional>

/**
 * @brief Exception type carrying a MySQL/MariaDB error message.
 *
 * @note what() is not overridden; read the message with GetErrorMessage() or _strError.
 */
class CMySQL_Exception : public std::exception
{
public:
    // Constructors / Destructors

    /**
     * @brief Creates an exception capturing the pending error of a connection.
     * @param pConnection Connection to query via mysql_error(); if nullptr, the message stays empty.
     */
    CMySQL_Exception(MYSQL* pConnection = nullptr) noexcept;

    // Methods

    /**
     * @brief Retrieves the error message captured at construction time.
     *
     * Does not modify the exception, so it can be called on a const object.
     *
     * @param strError Receives the error message text (empty if none was captured).
     * @return Always true.
     */
    bool GetErrorMessage(std::string& strError) const;

    // Data members
    std::string _strError; ///< Error text captured from the client library.
};

/**
 * @brief Thin RAII wrapper around a single MySQL/MariaDB client connection.
 *
 * The connection is released automatically on destruction. Thread-safe: every public
 * method serializes access to the underlying MYSQL handle with an internal
 * recursive mutex, so one instance may be shared between threads. The class is
 * not copyable.
 */
class CMySQL_Database {
public:
    // Constructors / Destructors

    /** @brief Creates a disconnected database object. */
    CMySQL_Database() noexcept;

    /** @brief Closes the connection, if any. */
    ~CMySQL_Database() noexcept;

    /**
     * @brief Closes the connection (if open) and resets the connected state.
     *
     * Safe to call repeatedly. Logs a message to std::cout when a connection is closed. Also frees a handle left allocated by a failed Connect().
     */
    void Close() noexcept;

    // Attributes

    /**
     * @brief Reports whether the connection is open.
     * @return true if a connection was successfully established and not yet closed.
     */
    [[nodiscard]] bool IsConnected() const noexcept;

    /**
     * @brief Queries the server version using "SELECT VERSION()".
     *
     * Prints the server version (when obtained) and the client library version
     * to std::cout. Query failures are logged to std::cerr, not thrown. When not
     * connected, no query is sent and only the client version is printed.
     *
     * @return The server version string, or an empty string if not connected or the query failed.
     */
    [[nodiscard]] std::string GetVersion() const noexcept;

    /**
     * @brief Enables or disables autocommit mode on the connection.
     *
     * When enabling, any pending transaction is committed first. The connection
     * state is checked first; if not connected, nothing is done.
     *
     * @param autoCommit true to enable autocommit, false to start manual transaction mode.
     * @return true if the mode was changed successfully, false if not connected or the change failed.
     */
    [[nodiscard]] bool SetAutoCommit(bool autoCommit) const noexcept;

    // Methods

    /**
     * @brief Commits the current transaction.
     *
     * Does nothing if not connected. A failure is reported on std::cerr, not thrown.
     */
    void Commit() const noexcept;

    /**
     * @brief Rolls back the current transaction.
     *
     * Does nothing if not connected. A failure is reported on std::cerr, not thrown.
     */
    void Rollback() const noexcept;

    /**
     * @brief Opens a connection to a MySQL/MariaDB server.
     *
     * A failed mysql_init() is reported on std::cerr and returns false; a failed
     * mysql_real_connect() is reported by throwing CMySQL_Exception.
     *
     * @param strHostName Server host name or IP address.
     * @param strHostPort Server TCP port as a decimal string (must be numeric).
     * @param strUser     User name used to authenticate.
     * @param strPassword Password used to authenticate.
     * @param strDatabase Default database (schema) to select.
     * @return true if connected and autocommit was enabled, false if mysql_init failed
     *         or enabling autocommit failed.
     * @throws CMySQL_Exception if the connection attempt fails.
     * @throws std::invalid_argument if strHostPort is not numeric.
     * @throws std::out_of_range if strHostPort does not fit in an int.
     */
    bool Connect(const std::string& strHostName, const std::string& strHostPort, const std::string& strUser, const std::string& strPassword, const std::string& strDatabase);

    /**
     * @brief Executes a SQL statement on the open connection.
     *
     * The query text and, on success, the number of affected rows are logged to
     * std::cout. strResult is cleared, then filled with the values of the
     * result set, if any. The query text is sent as-is; callers must escape or
     * validate any untrusted values in it. If not connected, nothing is sent to
     * the server, strResult is left untouched and false is returned.
     *
     * @note All columns of all rows (and of every result set of a multi-statement
     *       query) are appended row by row.
     *       Statements that return no result set (INSERT, UPDATE, DELETE) succeed
     *       and leave strResult empty.
     *
     * @param strQuery The SQL statement to run.
     * @param strResult Receives the fetched values (cleared first).
     * @return true if the statement succeeded; false if not connected (a server
     *         failure is reported by exception, never by a false return).
     * @throws CMySQL_Exception if the server rejects the statement; the message
     *         holds the client library's error text.
     */
    bool Execute(const std::string& strQuery, std::vector<std::string>& strResult) const;

    /**
     * @brief Executes a SQL statement after binding query attributes to it.
     *
     * Binds the parameters with mysql_bind_param(), sends the query with
     * mysql_real_query(), logs the affected row count to std::cout, then fills
     * strResult (cleared first) like the plain overload. If not connected, nothing is sent,
     * strResult is left untouched and false is returned.
     *
     * @note The attributes are read in SQL with mysql_query_attribute_string(),
     *       which is provided by the MySQL "query_attributes" component, not
     *       core SQL. Without it the server fails with "FUNCTION
     *       mysql_query_attribute_string does not exist" (ERROR 1305). Requirements:
     *       - MySQL server and client library 8.0.23 or later (not MariaDB).
     *       - The component installed once by an admin:
     *         INSTALL COMPONENT 'file://component_query_attributes';
     *       - Attribute names in strParamName must match the names used in the SQL
     *         exactly; a missing attribute yields NULL.
     *
     * @param strQuery      The SQL statement to run.
     * @param nParamCount   Number of entries in pParamBind and strParamName.
     * @param pParamBind    Array of bind descriptors; must stay valid for the call.
     * @param strParamName  Array of attribute names matching pParamBind.
     * @param strResult     Receives the fetched values (cleared first).
     * @return The status of the last client call executed, or false if not connected.
     * @throws CMySQL_Exception if binding or sending the query is reported as failed.
     */
    bool Execute(const std::string& strQuery, const unsigned int& nParamCount, MYSQL_BIND* pParamBind, const char** strParamName, std::vector<std::string>& strResult) const;

    /**
     * @brief Executes a prepared statement with named parameters and optional callbacks.
     *
     * Prepares strStatement, then, while pfnBeforeCallback returns true, binds the
     * parameters by name (mysql_stmt_bind_named_param()) so the caller can refill
     * pParamBind on each iteration. Executes the statement, then invokes
     * pfnAfterCallback. Failures are reported on std::cerr, not thrown. The
     * statement handle is always closed before returning. If not connected,
     * nothing is sent and false is returned. Unlike the other overloads this
     * one is non-const.
     *
     * @note Result sets are not fetched; strResult is not modified.
     * @note The result of closing the statement handle is ignored; the return
     *       value reflects the last init/prepare/bind/execute step.
     *
     * @param strStatement      The SQL statement to prepare, with named placeholders.
     * @param nParamCount       Number of entries in pParamBind and strParamName.
     * @param pParamBind        Array of bind descriptors; must stay valid for the call.
     * @param strParamName      Array of parameter names matching pParamBind.
     * @param strResult         Currently unused.
     * @param pfnBeforeCallback Called before each bind; return false to stop binding.
     *                          Ignored if empty or nParamCount is 0.
     * @param pfnAfterCallback  Called after a successful execution; may be empty.
     * @return true if the statement was prepared, bound (if requested) and executed
     *         successfully; false if not connected, or if allocation, preparing,
     *         binding or execution failed.
     */
    bool Execute(const std::string& strStatement, const unsigned int& nParamCount, MYSQL_BIND* pParamBind, const char** strParamName, std::vector<std::string>& strResult,
        const std::function<bool()>& pfnBeforeCallback,
        const std::function<bool()>& pfnAfterCallback);

protected:
    // Member variables
    MYSQL* m_pConnection;  ///< Native client handle; nullptr when not allocated.
    MYSQL_STMT* m_pStatement; ///< Prepared-statement handle; nullptr when not allocated.
    bool m_bIsConnected;   ///< true only after a successful Connect().
    std::string m_strVersion; ///< Server version cached by Connect(); empty if unknown.
    mutable std::recursive_mutex m_pMutex; ///< Guards all members and serializes use of the handle.
};

#endif // INTELLIDATA_H
