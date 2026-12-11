# SQLite 3.51.1

Vendored upstream amalgamation: `sqlite3.c`, `sqlite3.h`, `sqlite3ext.h`.

Source: https://www.sqlite.org/2025/sqlite-amalgamation-3510100.zip

Downloaded archive SHA-256:

`84a85d6a1b920234349f01720912c12391a4f0cb5cb998087e641dee3ef8ef2e`

SQLite is in the public domain. Upstream legal statement: https://www.sqlite.org/copyright.html
The upstream source header also contains the authors' public-domain dedication.

The application statically links this fixed source, enables foreign keys per connection,
and uses STRICT tables (requires SQLite 3.37+). End users do not install a SQLite server.

No upstream source modifications were made. Repository CRUD belongs to the team member A;
the leader baseline supplies only the thread-confined connection and schema initialization.
