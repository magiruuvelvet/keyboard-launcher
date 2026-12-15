#pragma once

#include <string>

#ifdef KBD_LAUNCHER_NONDUMPABLE
// keeps the process from dumping core and from being traced or having its memory read by other
// processes of the same user, root aside. it covers every thread and the toolkit's copies of
// prompt input, which no per-buffer measure reaches. processes it spawns get the default back with
// execve. false with error, also under a debugger on FreeBSD
bool nondumpable_apply(std::string *error);
#endif
