#ifndef HELPER
#define HELPER

#include <string>

void replaceAll(std::string& str, const std::string& from, const std::string& to);
std::string& stripHTMLTags(std::string& s);

// Version of the running RetroShare GUI (not the one the plugin was built against).
std::string guiVersion();

#endif // HELPER

