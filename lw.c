#include <windows.h>
#include <stdio.h>
static BOOL CALLBACK cb(HWND h, LPARAM l){char c[80]="",t[80]="";RECT r;DWORD p;GetClassNameA(h,c,80);GetWindowTextA(h,t,80);GetWindowRect(h,&r);GetWindowThreadProcessId(h,&p);
printf("%p vis=%d icon=%d style=%lx ex=%lx %ld,%ld %ldx%ld pid=%lx [%s] [%s]\n",h,IsWindowVisible(h),IsIconic(h),GetWindowLongA(h,GWL_STYLE),GetWindowLongA(h,GWL_EXSTYLE),r.left,r.top,r.right-r.left,r.bottom-r.top,p,c,t);return TRUE;}
int main(void){EnumWindows(cb,0);printf("fg %p\n",GetForegroundWindow());return 0;}
