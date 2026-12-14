// runtime defaults of the test binary, looked up by each sanitizer runtime and inert without
// one. the *SAN_OPTIONS environment variables still override them. leak detection is off by
// default on some libcs (musl), and abort_on_error lets Catch2 report the failing test case

extern "C" const char *__asan_default_options() {
    return "detect_leaks=1:abort_on_error=1";
}

extern "C" const char *__ubsan_default_options() {
    return "print_stacktrace=1:halt_on_error=1";
}

// on x86_64 musl, every longjmp aborts TSan with "can't find longjmp buf": its interceptor always
// reverses glibc's stack pointer mangling of jmp_buf, which musl doesn't apply. the YAML parser
// guard longjmps on invalid YAML, which TSan runs on musl avoid with "~[config]~[yaml_doc]~[freerdp]".
// glibc is unaffected
extern "C" const char *__tsan_default_options() {
    return "halt_on_error=1";
}

// suppression lists, one "<type>:<pattern>" entry per line.
//
// libvirt's test driver trips both sanitizers on its own, with libvirt 12.3 and a bare open and
// close outside this project. the "[virsh]" tests are hidden for that reason and run only when
// selected.
//
// - libvirt never frees the classes its test driver registers on first use,
//   a fixed 263 bytes with a bare open and close.
//   the entry below matches only with ASAN_OPTIONS=fast_unwind_on_malloc=0,
//   since the fast unwinder stops in GLib, which lacks frame pointers.
// - a failed open of a missing test driver file destroys a mutex it still holds,
//   all on the calling thread, which TSan reports as "destroy of a locked mutex".
//
extern "C" const char *__lsan_default_suppressions() {
    return "leak:virClassNew\n";
}

extern "C" const char *__tsan_default_suppressions() {
    return "";
}
