// JUCE built with clang for Windows calls the UCRT's _get_tzname (juce::Time::getTimeZone); MinGW-w64's default C runtime
// (msvcrt) has no _get_tzname, so this supplies it from tzname.  Nothing here outside MinGW-w64 with msvcrt.
#if defined(__MINGW32__) && !defined(_UCRT)
#include <cerrno>
#include <cstring>
#include <ctime>

extern "C" {
static errno_t aseries_get_tzname(size_t* len, char* buf, size_t size, int index)
{
    if (index < 0 || index > 1 || (buf == nullptr && size != 0)) return EINVAL;
    const char* z = _tzname[index] ? _tzname[index] : "";
    const size_t n = std::strlen(z) + 1;
    if (len) *len = n;
    if (buf == nullptr) return 0;
    if (size < n) { if (size) buf[0] = 0; return ERANGE; }
    std::memcpy(buf, z, n);
    return 0;
}
// the header declares it __declspec(dllimport): callers go through this import pointer
errno_t (*__imp__get_tzname)(size_t*, char*, size_t, int) = aseries_get_tzname;
}
#endif
