// NativeBoy Studio - a tiny web server on this computer only (127.0.0.1), to try the browser version of
// a game: browsers do not run WebAssembly pages opened straight from the disk.
#pragma once
#include <string>

// serves the files of `folder`; returns the address (http://127.0.0.1:<port>/) or "" with err
std::string web_serve(const std::string& folder, std::string& err);
void web_stop();
