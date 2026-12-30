#pragma once

#include <string>

// A port of 127.0.0.1, which is where the editor's MCP server listens: whether a program has
// it, and taking it to listen on. Nothing here depends on the editor or the engine.

// Whether a program on this computer listens on that port. Nothing is sent to that program:
// the port is asked for and let go at once. False for port 0 and when the system does not say.
bool localPortTaken(unsigned short port);

// No socket.
inline constexpr unsigned long long kNoLocalListener = static_cast<unsigned long long>(-1);

// A socket that listens on that port for this program alone: while it is held, anything else
// that asks for the port is refused, a second call here included. Gives the socket as the
// system names it, or kNoLocalListener with why; `taken`, when given, says whether the reason
// is that a program has the port. Port 0 asks the system for a free one.
unsigned long long listenOnLocalPort(unsigned short port, std::string& error, bool* taken = nullptr);

// Lets go of a socket listenOnLocalPort gave. The port is to be had again at once.
void closeLocalListener(unsigned long long listener);
