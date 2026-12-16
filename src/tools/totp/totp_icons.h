#pragma once

#include <string>
#include <string_view>

// the name of the icons directory inside the database's directory
constexpr std::string_view TOTP_ICONS_DIR = "icons";

// the image of an entry in the database at database for the file at path, both absolute or relative
// to the working directory. a path below the icons directory is kept, any other file is copied
// there under its last component, or reused when a file of that name holds the same bytes. stored
// is the image path relative to the database's directory. false with error, which leaves the icons
// directory as it was
bool totp_icons_place(const std::string &database, const std::string &path, std::string *stored, std::string *error);
