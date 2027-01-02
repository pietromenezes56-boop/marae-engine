Marae Engine 0.2.1 — Linux x64

INSTALLATION
1. Extract the archive:
     tar -xzf MaraeEngine-Linux-x64-Portable.tar.gz
2. Enter the extracted folder:
     cd MaraeEngine-Linux
3. Start the launcher:
     ./MaraeEngine.sh

The editor opens in the Project Hub without demo projects. Create a project
there. Store projects outside the application folder.

REQUIREMENTS
- 64-bit Linux with a recent glibc (Ubuntu 22.04 or equivalent).
- OpenGL 3.3 compatible graphics driver (Mesa, NVIDIA or AMD).
- Zenity or kdialog for native file dialogs (recommended).
- .NET 8 Runtime (optional; required for C# scripts).

On Ubuntu/Debian:
  sudo apt install zenity dotnet-runtime-8.0

The source code and build instructions are available in the v0.2.1 source
archive. This is an early release; back up project files before testing.
