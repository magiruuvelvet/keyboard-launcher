// runtime defaults of the test binary, looked up by each sanitizer runtime and inert without
// one; the *SAN_OPTIONS environment variables still override them. leak detection is off by
// default on some libcs (musl), and abort_on_error lets Catch2 report the failing test case

extern "C" const char *__asan_default_options() {
    return "detect_leaks=1:abort_on_error=1";
}

extern "C" const char *__ubsan_default_options() {
    return "print_stacktrace=1:halt_on_error=1";
}

// on x86_64 musl, every longjmp aborts TSan with "can't find longjmp buf": its interceptor always
// reverses glibc's stack pointer mangling of jmp_buf, which musl doesn't apply. the config parser
// guard longjmps on invalid YAML, so TSan runs on musl exclude "[config]"; glibc is unaffected
extern "C" const char *__tsan_default_options() {
    return "halt_on_error=1";
}

// suppression lists, one "<type>:<pattern>" entry per line
extern "C" const char *__lsan_default_suppressions() {
    return "";
}

extern "C" const char *__tsan_default_suppressions() {
    return "";
}
