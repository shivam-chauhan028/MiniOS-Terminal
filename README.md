# MiniOS Terminal

A mini operating-system shell written in **C++17** that simulates an in-memory file system. It runs in two modes: as a normal **command-line terminal**, or as a **web terminal** in the browser (served by a small C++ HTTP server using [cpp-httplib](https://github.com/yhirose/cpp-httplib)).

The project is built to practice **Object-Oriented Programming**: every concept below is used in the actual design.

## Features

- Hierarchical file system with files and directories (absolute and relative paths, `.` and `..`)
- 18 shell commands (see table below)
- Persistent storage: the whole file system is saved to `minios.dat` and reloaded on startup
- Safe saving (writes a temp file first, then renames it) and validation when loading a corrupted data file
- Quoted arguments support, e.g. `write notes.txt "hello world"`
- Custom error handling with an `FSException` class and error types
- Browser-based terminal UI (HTML + JavaScript) talking to the C++ backend through a `POST /api/run` endpoint

## OOP Concepts Used

| Concept | Where it is used |
|---|---|
| **Abstraction** | `Node` and `Command` are abstract base classes with pure virtual functions |
| **Inheritance** | `File` and `Directory` inherit from `Node`; every command (`LsCommand`, `CdCommand`, ...) inherits from `Command` |
| **Polymorphism** | Commands are stored as `unique_ptr<Command>` in a map and executed via `execute()`; `Node` methods like `getSize()`, `display()` and `clone()` are overridden |
| **Encapsulation** | Data members are `private`/`protected` and accessed through getters and setters |
| **Operator overloading** | `Directory::operator+=` adds children, `operator[]` finds a child, `operator<<` prints a node |
| **Composite pattern** | A `Directory` holds a list of `Node`s, which can themselves be directories |
| **Smart pointers / RAII** | `unique_ptr` manages ownership of all nodes, no manual `delete` |
| **Exception handling** | `FSException` with `ErrorType` (invalid arguments, not found, already exists, permission denied, invalid path) |

## Commands

| Command | Description |
|---|---|
| `help` | List all commands |
| `clear` | Clear the terminal |
| `exit` | Exit the shell (CLI mode) |
| `pwd` | Print current directory |
| `ls [path]` | List directory contents |
| `cd <path>` | Change directory |
| `mkdir <path>` | Create a directory |
| `touch <path>` | Create an empty file |
| `cat <file>` | Print file content |
| `write <file> ["text"]` | Overwrite file content |
| `append <file> "text"` | Append to a file |
| `rm <path>` / `rm -r <dir>` | Delete a file / directory |
| `tree [path]` | Show directory structure |
| `du [path]` | Show size in bytes |
| `rename <path> <newname>` | Rename in the same directory |
| `cp [-r] <src> <dest>` | Copy a file or directory |
| `mv <src> <dest>` | Move or rename |
| `find <name>` | Find by name |
| `find -type f <name>` | Find files only |
| `find -ext <ext> [minsize]` | Find by extension and optional minimum size |
| `st <path>` | Show creation time |
| `save [file]` / `load [file]` | Save or load the file system |

## Project Structure

```
MiniOS-Terminal/
├── main.cpp      # all C++ source (file system, commands, shell, CLI + server mode)
├── httplib.h     # cpp-httplib (single-header HTTP library, MIT licensed)
├── web/
│   └── index.html   # browser terminal UI
├── Makefile
└── README.md
```

## Build and Run

### CLI mode

```sh
g++ -std=c++17 main.cpp -o minios
./minios            # on Windows: minios.exe
```

You can also pass a custom data file: `./minios mydata.dat`

### Web terminal mode

The web mode needs `httplib.h` next to `main.cpp` and the `web/` folder with `index.html`.

```sh
# Linux / macOS
g++ -std=c++17 -DFILESYSTEM_NO_MAIN main.cpp -o minios_server -pthread

# Windows (MinGW)
g++ -static -std=c++17 main.cpp -o minios_server.exe -lws2_32 -DFILESYSTEM_NO_MAIN -D_WIN32_WINNT=0x0A00
```

Run it from the project folder, then open **http://localhost:8080** in your browser:

```sh
./minios_server [data-file] [port]
```

## Example Session

```
user@mini-os:/$ mkdir projects
user@mini-os:/$ cd projects
user@mini-os:/projects$ touch notes.txt
user@mini-os:/projects$ write notes.txt "Hello MiniOS"
user@mini-os:/projects$ cat notes.txt
Hello MiniOS
user@mini-os:/projects$ tree /
/
└── projects/
    └── notes.txt
```

## Tech Stack

C++17, STL (`vector`, `map`, `unique_ptr`, `chrono`), cpp-httplib, HTML/CSS/JavaScript

## Author

Shivam Chauhan | (https://www.linkedin.com/in/shivam-chauhan-5b74b4404) | https://github.com/shivam-chauhan028
