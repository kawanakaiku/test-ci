/* RevokeDragDrop() from other threads and processes */
#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#include <stdio.h>
static LONG refs;
static HRESULT WINAPI qi(IDropTarget *i, REFIID r, void **o){ if(IsEqualGUID(r,&IID_IUnknown)||IsEqualGUID(r,&IID_IDropTarget)){InterlockedIncrement(&refs);*o=i;return S_OK;} *o=NULL; return E_NOINTERFACE; }
static ULONG WINAPI ar(IDropTarget *i){ return InterlockedIncrement(&refs); }
static ULONG WINAPI rl(IDropTarget *i){ return InterlockedDecrement(&refs); }
static HRESULT WINAPI de(IDropTarget *i, IDataObject *d, DWORD k, POINTL p, DWORD *e){ return S_OK; }
static HRESULT WINAPI dov(IDropTarget *i, DWORD k, POINTL p, DWORD *e){ return S_OK; }
static HRESULT WINAPI dl(IDropTarget *i){ return S_OK; }
static IDropTargetVtbl vt = { qi, ar, rl, de, dov, dl, de };
static IDropTarget dt = { &vt };
static BOOL CALLBACK pe(HWND h, LPSTR n, HANDLE v, ULONG_PTR l){ if ((ULONG_PTR)n >> 16) printf(" %s=%p", n, v); else printf(" #%u=%p", (unsigned)(ULONG_PTR)n, v); return TRUE; }
static void state(const char *w, HWND h){ printf("%s: refs %ld props", w, refs); EnumPropsExA(h, pe, 0); printf("\n"); fflush(stdout); }
static HWND win(void){ return CreateWindowA("static","t",WS_OVERLAPPEDWINDOW,0,0,99,99,0,0,0,0); }
static DWORD WINAPI thr(void *a){ HWND h=a; HRESULT hr;
    hr=RevokeDragDrop(h); printf(" other thread, no OLE: %08lx\n",hr);
    OleInitialize(NULL); hr=RevokeDragDrop(h); printf(" other thread, OLE: %08lx\n",hr);
    hr=RevokeDragDrop(h); printf(" other thread again: %08lx\n",hr); OleUninitialize(); return 0; }
static void pump(HANDLE o){ MSG m; while (MsgWaitForMultipleObjects(1,&o,FALSE,INFINITE,QS_ALLINPUT)==1) while(PeekMessageA(&m,0,0,0,PM_REMOVE)) DispatchMessageA(&m); }
static void child(const char *mode, HWND h){ char self[MAX_PATH], cmd[600]; STARTUPINFOA si={sizeof(si)}; PROCESS_INFORMATION pi;
    GetModuleFileNameA(0,self,MAX_PATH); sprintf(cmd,"\"%s\" %s %Iu",self,mode,(ULONG_PTR)h);
    if(!CreateProcessA(0,cmd,0,0,TRUE,0,0,0,&si,&pi)){printf("CreateProcess %lu\n",GetLastError());return;} pump(pi.hProcess); }
int main(int c, char **v){ HWND h; HRESULT hr; HANDLE t;
    if (c==3){ h=(HWND)(ULONG_PTR)_strtoui64(v[2],0,10);
        if(*v[1]=='r'){ hr=RevokeDragDrop(h); printf(" other process, no OLE: %08lx\n",hr); fflush(stdout); return 0; }
        OleInitialize(NULL);
        if(*v[1]=='R'){ hr=RevokeDragDrop(h); printf(" other process, OLE: %08lx\n",hr); hr=RevokeDragDrop(h); printf(" other process again: %08lx\n",hr); }
        if(*v[1]=='G'){ hr=RegisterDragDrop(h,&dt); printf(" other process register: %08lx refs %ld\n",hr,refs); }
        fflush(stdout); OleUninitialize(); return 0; }
    OleInitialize(NULL);
    h=win(); state("new window",h); child("R",h); child("G",h); state("after",h);
    hr=RegisterDragDrop(h,&dt); printf("register %08lx\n",hr); state("registered",h);
    child("r",h); state("after r",h); child("G",h); child("R",h); state("after R",h);
    hr=RevokeDragDrop(h); printf("own revoke %08lx\n",hr); state("own revoke",h);
    h=win(); hr=RegisterDragDrop(h,&dt); printf("register %08lx\n",hr); state("registered",h);
    t=CreateThread(0,0,thr,h,0,0); pump(t); state("after thread",h);
    hr=RegisterDragDrop(h,&dt); printf("register again %08lx\n",hr); hr=RevokeDragDrop(h); printf("own revoke %08lx\n",hr); state("own revoke",h);
    OleUninitialize(); state("uninit",h); return 0; }
