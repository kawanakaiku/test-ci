#include <windows.h>
#include <stdlib.h>
#include <stdio.h>
int main(int c,char**v){POINT p;SetCursorPos(atoi(v[1]),atoi(v[2]));GetCursorPos(&p);printf("probe cursor %ld %ld\n",p.x,p.y);return 0;}
