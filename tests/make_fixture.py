"""Write a Telethon-shaped session file for the C tests to read."""
import sqlite3
import sys

path = sys.argv[1]
entities = int(sys.argv[2]) if len(sys.argv) > 2 else 899

connection = sqlite3.connect(path)
connection.executescript(
    """
    create table version (version integer primary key);
    create table sessions (
        dc_id integer primary key,
        server_address text,
        port integer,
        auth_key blob,
        takeout_id integer
    );
    create table entities (
        id integer primary key,
        hash integer not null,
        username text,
        phone integer,
        name text,
        date integer
    );
    """
)
connection.execute(
    "insert into sessions values (?,?,?,?,?)",
    (4, "149.154.167.91", 443, bytes(range(256)), None),
)
connection.executemany(
    "insert into entities values (?,?,?,?,?,?)",
    [(i, 1, None, None, None, 0) for i in range(1, entities + 1)],
)
connection.commit()
connection.close()
