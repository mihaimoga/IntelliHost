# IntelliHost

IntelliHost is a simpler, flexible, lower-cost SharePoint alternative. It consists of a multi-threaded TCP **server** and a command-line **client** written in C++ (C++26), portable between Linux and Windows.

> **Status:** work in progress. Currently the client can request a token from the server, which stores it in MySQL; `--download`, `--upload` and `--delete` are parsed and validated but not implemented yet.

## Layout

| Path | Description |
|------|-------------|
| `Server/` | `IntelliHostServer`: accepts connections, one thread per client |
| `Client/` | `IntelliHostClient` command-line tool and `IntelliTest` socket unit tests |
| `Server/IntelliDemo.cpp` | Standalone MySQL demo (prints `SELECT VERSION(), NOW()` using `IntelliHost.xml`); not built by CMake |
| `IntelliHost.sql` | MySQL schema (`username`, `filename`, `filedata`) |

Both programs build on Linux and Windows and share `SocketSTL` (cross-platform socket wrapper), `SocketSSL` (OpenSSL TLS socket), `tinyxml2` (configuration) and `SHA256` from `Client/`. The server also contains `IntelliData` (MySQL wrapper).

`CSocketSSL` (`Client/SocketSSL.h`) subclasses `CSocketSTL` with the same interface and adds TLS: the client handshake (SNI, host name or IP verification, TLS 1.2 minimum) runs in `Connect`/`CreateAndConnect`, the server handshake in `Accept` after `LoadCertificate`; `LoadCABundle` and `SetVerifyPeer` control peer verification. It is compiled and linked into both programs, but **the client and server still communicate over plain `CSocketSTL`**; TLS is not yet enabled in the protocol.

## Building

Requires CMake 3.25+, a C++26-capable compiler (GCC or Clang on Linux, MSVC on Windows), OpenSSL (headers and libraries, found by CMake's `find_package(OpenSSL)`; required by both programs) and, for the server, the MySQL client library and headers (`mysql.h`, `libmysqlclient`). Token storage needs a MySQL server and client library **8.0.23 or later** with the `query_attributes` component (see [Database](#database)); MariaDB is not supported for it.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build      # runs the IntelliTest socket tests
```

On Windows the targets link `ws2_32` and `secur32` automatically. The CMake files request `cxx_std_26`, so use a recent compiler (and CMake 3.30+ for MSVC).

A CLion project is included, with Debug and Release CMake profiles (`.idea/cmake.xml`).

## Configuration

Both programs read `IntelliHost.xml` from the **current working directory**. CMake copies each file next to its binary (`IntelliHostClient` and `IntelliHostServer`) when the project is configured. Edit the copy in the build directory, or the source file and reconfigure.

**Server** (`Server/IntelliHost.xml`): every element is required.

```xml
<IntelliHost>
    <ServerPort>8080</ServerPort>
    <HostName>localhost</HostName>
    <HostPort>3306</HostPort>
    <Database>MySQL_database</Database>
    <Username>MySQL_username</Username>
    <Password>MySQL_password</Password>
</IntelliHost>
```

`ServerPort` is the port the server listens on; the other elements describe the MySQL database. The server prints the loaded values, including the password, at startup, so avoid sharing its console output.

**Client** (`Client/IntelliHost.xml`):

```xml
<IntelliHost>
    <ServerIP>127.0.0.1</ServerIP>
    <ServerPort>8080</ServerPort>
</IntelliHost>
```

## Usage

Start the server, then run the client:

```sh
./IntelliHostServer

./IntelliHostClient --help
./IntelliHostClient --version
./IntelliHostClient --generate-token
./IntelliHostClient <--download|--upload|--delete> --input-file FILE --output-folder FOLDER \
                    [--token TOKEN] [--machine HOST:PORT]
```

- `--help` and `--version` are only valid as the sole argument; `--version` prints `<program>v0.0.1`, and `--help` prints the usage text to stderr.
- `--generate-token` takes no other parameters. It prints the user ID, machine ID and UTC time, connects to the server, prints the `TokenID` it returns and finally `Operation completed in N milliseconds`.
  - User ID: on Windows the user principal name (falling back to the account name), on Linux the effective user from the password database (falling back to `$USER`).
  - Machine ID: on Windows the fully qualified DNS name (falling back to the NetBIOS name), on Linux the kernel host name.
  - Date and time: current UTC time as `YYYY-MM-DDTHH:MM:SSZ`.
- `--machine HOST:PORT` overrides the server address from `IntelliHost.xml`. The last `:` separates host from port; both must be non-empty and the port numeric, otherwise the client prints `error: machine must be in HOST:PORT form`.
- `--token` overrides the `TOKEN_ID` environment variable.
- `--download`, `--upload` and `--delete` require `--input-file`, `--output-folder` and a token.
- Only one action may be given; every option takes exactly one value (non-empty, not starting with `--`) and may be specified once. Parse errors print `error: ...` plus the usage text and exit with failure.

## Protocol

The server listens on `ServerPort` (IPv4, TCP) and serves each accepted connection on its own detached thread. Reads wait up to 1 second for data and a failed packet is retried up to 3 times. Packet buffers are 64 KiB (`0x10000`), so a payload can be at most 65531 bytes. The server tracks the number of active client connections.

Every message is a framed packet:

```
STX | length (2 bytes, big-endian) | payload | ETX | LRC
```

`LRC` is the XOR of the payload bytes (STX, length and ETX are not included). The sender starts with `ENQ` and waits for `ACK`; the receiver answers each packet with `ACK`, or `NAK` when the LRC does not match (up to 3 attempts). Payload strings include their terminating null.

Token generation conversation:

| Step | Client sends | Server replies |
|------|--------------|----------------|
| 1 | `IntelliHost` (protocol identifier) | `OK` |
| 2 | `GenerateToken` | `OK` |
| 3 | user ID, machine ID, UTC date and time (three packets) | |
| 4 | | `TokenID` |

If the server does not recognise the protocol identifier or the command, it replies with an error message (`Error: Unknown protocol identifier` or `Error: Unknown command`) instead of `OK` and ends the conversation. If any other step fails (bad LRC after all retries, timeout), the server stops silently and closes the connection. The client prints that message to stderr and exits with a failure status. The server sends the token with a trailing `EOT`, which the client waits for to end the exchange. The token is a fixed-length, 64-character lowercase hexadecimal string (256 bits): an HMAC-SHA256 over the length-prefixed `UserID`, `MachineID` and `DateTime`, keyed with 256 random bits from the operating system's random source. Because the key is random and fresh for every request, the token cannot be predicted or recomputed from its (guessable) inputs; it fits the `VARCHAR(64)` `token` column in `IntelliHost.sql`.

The server stores each token in the `username` table (`user_id`, `computer_id`, `last_updated`, `token`): it opens a database connection per request, inserts a row and, if that fails because the user already has one, updates it with the new machine ID, time (`NOW()`) and token. Values are passed as MySQL query attributes (`mysql_query_attribute_string`), never spliced into the SQL text. If the database write fails, the server logs `Failed to write token to database` and sends the client a token of `#` characters instead, so a token that was never stored cannot be used.

### Diagnostics

The server logs client connections and disconnections (with peer address and port), the received `UserID`, `MachineID` and `DateTime`, and the generated `TokenID` to stdout. The client prints the same three values, `Connected to HOST:PORT...`, `Protocol acknowledged!`, `Command sent!` and the `TokenID`. Packet-level socket failures are reported as `ReadBuffer error:` / `WriteBuffer error:`. Failures go to stderr, prefixed `Accept Error:` (a connection could not be accepted; the server keeps running), `Server Error:` (a socket failure; fatal when binding/listening, otherwise it ends only that client's session) or `Error: invalid ServerPort:` (bad port in `IntelliHost.xml`). The client reports connection problems as `Client Error:`.

## Database

`IntelliHost.sql` (re)creates the MySQL tables `username` (user, machine and token, with unique indexes on `user_id` and `token`), `filename` (file path, size, owner and SHA-256) and `filedata` (file content). Running it drops any existing tables with those names. The server connects using the settings in `IntelliHost.xml` for each token request and currently only uses `username`; database errors are logged to stderr as `MySQL Error:`.

The server's MySQL access goes through `Server/IntelliData.h`: `CMySQL_Database` is a thin RAII, non-copyable wrapper around one connection (thread-safe: every method is serialized by an internal recursive mutex; the server still opens one per request) offering `Connect` (enables autocommit), `Close`, `IsConnected`, `GetVersion`, `SetAutoCommit`, `Commit`, `Rollback` and three `Execute` overloads: plain, with bound query attributes, and a non-const prepared-statement form taking named parameters plus optional before/after callbacks (it reports failures on stderr instead of throwing, does not fetch result sets, and is not used by the server yet). Failures of the other methods are thrown as `CMySQL_Exception`, which carries the client library's error text. Token storage uses the query-attribute overload, which requires:

- MySQL server and client library 8.0.23 or later (not MariaDB);
- the component installed once by an administrator: `INSTALL COMPONENT 'file://component_query_attributes';`

Without it, statements fail with `FUNCTION mysql_query_attribute_string does not exist` (ERROR 1305).

## Contributing and security

See [CONTRIBUTING.md](CONTRIBUTING.md), [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) and [SECURITY.md](SECURITY.md).

## License

GNU General Public License v3.0 or later. See [LICENSE](LICENSE).
