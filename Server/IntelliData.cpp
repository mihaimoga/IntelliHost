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

#include "IntelliData.h"

/** @copydoc CDatabaseSTL::CDatabaseSTL() */
CDatabaseSTL::CDatabaseSTL() noexcept
{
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
    // Only release the handle if one was allocated
    if (_pConnection != nullptr) {
        mysql_close(_pConnection);
        _pConnection = nullptr;
        _bIsConnected = false;
    }
}

/** @copydoc CDatabaseSTL::IsConnected() */
bool CDatabaseSTL::IsConnected() const noexcept
{
    return _bIsConnected;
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
    std::cout << "Connected to " << strHostName << ":" << strHostPort << "/" << strDatabase << std::endl;
    _bIsConnected = true;
    return _bIsConnected;
}
