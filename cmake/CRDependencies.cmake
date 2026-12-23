include_guard(GLOBAL)

# zstd for chunk compression
find_package(zstd CONFIG REQUIRED)

# BLAKE3 for content hashing
find_package(BLAKE3 CONFIG REQUIRED)

# SQLite for the depot metadata and the workspace state, wrapped by Database in Crumb.Common.
find_package(unofficial-sqlite3 CONFIG REQUIRED)
add_library(SQLite::SQLite3 ALIAS unofficial::sqlite3::sqlite3)

# mbedTLS for TLS. See `SecureSocket` in the src
find_package(MbedTLS CONFIG REQUIRED)

# Argon2 for password hashing on the server.
find_package(unofficial-argon2 CONFIG REQUIRED)
add_library(Argon2::Argon2 ALIAS unofficial::argon2::libargon2)
