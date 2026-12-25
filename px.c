/* counts Commit and WaitForCommitCompletion of the real dcomp.dll, one line per second in C:\px.log */
#include <windows.h>
#include <stdio.h>
typedef HRESULT (WINAPI *slot)(void *); typedef HRESULT (WINAPI *cr)(void *, const GUID *, void **);
static slot commit0, wait0; static LONG commits, waits, longw; static LONGLONG waited, f; static HMODULE real; static LONG once;
static LONGLONG q(void){LARGE_INTEGER a;QueryPerformanceCounter(&a);return a.QuadPart;}
static HRESULT WINAPI commit1(void *t){InterlockedIncrement(&commits);return commit0(t);}
static HRESULT WINAPI wait1(void *t){LONGLONG a=q();HRESULT r=wait0(t);a=q()-a;InterlockedIncrement(&waits);if(a*1000/f>=2)InterlockedIncrement(&longw);InterlockedExchangeAdd64(&waited,a);return r;}
static DWORD WINAPI th(void *x){int i;for(i=1;;i++){FILE *o;Sleep(1000);o=fopen("C:\\px.log","a");if(!o)continue;fprintf(o,"probe px %d commit %ld wait %ld long %ld waited %lld ms\n",i,InterlockedExchange(&commits,0),InterlockedExchange(&waits,0),InterlockedExchange(&longw,0),InterlockedExchange64(&waited,0)*1000/f);fclose(o);}}
static HRESULT mk(const char *n, void *a, const GUID *g, void **o)
{
    HRESULT hr; cr p; if(!real){LARGE_INTEGER l;QueryPerformanceFrequency(&l);f=l.QuadPart;real=LoadLibraryA("C:\\windows\\system32\\dcomp.dll");}
    p=(cr)(void*)GetProcAddress(real,n); if(!p)return E_NOTIMPL; hr=p(a,g,o);
    if(SUCCEEDED(hr)&&!InterlockedExchange(&once,1)){void **v=*(void***)*o;DWORD old;VirtualProtect(v,64,PAGE_READWRITE,&old);commit0=(slot)v[3];wait0=(slot)v[4];v[3]=(void*)commit1;v[4]=(void*)wait1;CloseHandle(CreateThread(0,0,th,0,0,0));}
    return hr;
}
__declspec(dllexport) HRESULT WINAPI DCompositionCreateDevice(void*a,const GUID*g,void**o){return mk("DCompositionCreateDevice",a,g,o);}
__declspec(dllexport) HRESULT WINAPI DCompositionCreateDevice2(void*a,const GUID*g,void**o){return mk("DCompositionCreateDevice2",a,g,o);}
__declspec(dllexport) HRESULT WINAPI DCompositionCreateDevice3(void*a,const GUID*g,void**o){return mk("DCompositionCreateDevice3",a,g,o);}
