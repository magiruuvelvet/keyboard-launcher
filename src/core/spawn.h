#pragma once

#include <span>
#include <string>
#include <vector>

// starts argv as a detached process: a new session, not a child of the caller once this returns,
// standard streams on /dev/null and no other inherited descriptor. argv[0] containing '/' is a
// path, relative ones resolving against cwd. any other name is searched in the PATH entry of
// environment, whose relative elements are skipped. environment holds "NAME=value" entries. false with error when argv
// is empty, cwd isn't an absolute path to a directory, the program isn't an executable file, or fork fails. a failure
// in the detached process goes unnoticed
bool spawn_detached(
    std::span<const std::string> argv, const std::string &cwd, std::span<const std::string> environment,
    std::string *error);

// argv that hands a path or URL to the desktop's default handler, started with spawn_detached
std::vector<std::string> spawn_open_argv(const std::string &target);
