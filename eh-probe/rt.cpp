/* clang で組むときの、静的な CRT の代わり (type_info の仮想関数表など)。cl では使わない */
#ifdef _WIN64
typedef unsigned __int64 size_t;
#else
typedef unsigned int size_t;
#endif
class type_info { public: virtual ~type_info(); void *p; char n[1]; };
type_info::~type_info() {}
void __cdecl operator delete(void *, size_t) noexcept {}
void __cdecl operator delete(void *) noexcept {}
extern "C" int _fltused = 1;
inline void *operator new(size_t, void *p) noexcept { return p; }
void make_type_info(void *p) { new (p) type_info; }
extern "C" size_t __cdecl strlen(const char *s) { size_t n = 0; while (((const volatile char *)s)[n]) n++; return n; }
