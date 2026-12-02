/* vpatch_th06 の待ちと表示の fps の計算を真似る (docs/research/xpth06)。
 *   vpwait.exe [秒 (30)] [SleepType (1)] [仕事の ms (3)] [結果のファイル (vpwait.txt)]
 * th06 と同じく timeBeginPeriod(1) を呼ぶ。コマ n の目標 = 基準 + n × 周波数 / 60。目標の 1 ms 手前 (SleepType=1、0 なら
 * 目標そのもの) まで waitable timer (相対時間)、残りを QPC で空回りし、明けた時刻を記録する。そのあと「仕事」を空回りで
 * 模す。記録が目標より遅れて次の目標も過ぎていたら基準を取り直す (vpatch と同じ)。
 * 0.5 秒ごとに freq × 30 / (t[c] − t[c−30]) を %.2f で出し、60.00 の割合、目標からの遅れ、timer の寝過ごしを数える。 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#define RING 512

static LONGLONG qpc(void)
{
    LARGE_INTEGER v;
    QueryPerformanceCounter( &v );
    return v.QuadPart;
}

int main( int argc, char **argv )
{
    int secs = argc > 1 ? atoi( argv[1] ) : 30;
    int sleeptype = argc > 2 ? atoi( argv[2] ) : 1;
    int work_ms = argc > 3 ? atoi( argv[3] ) : 3;
    const char *path = argc > 4 ? argv[4] : "vpwait.txt";
    LARGE_INTEGER f;
    LONGLONG freq, base, start, last_fps, margin, *ring, target, now;
    long long n = 0, count = 0, resync = 0, shown = 0, exact = 0;
    long long late[6] = {0}, over[6] = {0};
    static const double edges[5] = {10, 42, 200, 1000, 5000};
    double minfps = 1e9, maxfps = 0;
    HANDLE timer;
    FILE *out;
    MMRESULT (WINAPI *begin)( UINT );
    HMODULE winmm = LoadLibraryA( "winmm.dll" );
    char line[256];
    int i;

    begin = winmm ? (void *)GetProcAddress( winmm, "timeBeginPeriod" ) : NULL;
    if (begin) begin( 1 );
    QueryPerformanceFrequency( &f );
    freq = f.QuadPart;
    margin = sleeptype == 1 ? freq / 1000 : 0;
    timer = CreateWaitableTimerA( NULL, FALSE, NULL );
    ring = calloc( RING, sizeof(*ring) );
    out = fopen( path, "w" );
    if (!out) out = stdout;
    fprintf( out, "freq %lld sleeptype %d work %d ms timeBeginPeriod %s\n", freq, sleeptype, work_ms, begin ? "yes" : "no" );

    start = base = last_fps = qpc();
    while (qpc() - start < secs * freq)
    {
        LONGLONG wake_at, woke, d;
        double us;

        n++;
        target = base + n * freq / 60;
        now = qpc();
        if (now > target)
        {
            resync++;
            base = now;
            n = 0;
            continue;
        }
        wake_at = target - margin;
        if (wake_at > now)
        {
            LARGE_INTEGER due;
            due.QuadPart = -((wake_at - now) * 10000000 / freq);
            if (due.QuadPart < 0 && SetWaitableTimer( timer, &due, 0, NULL, NULL, FALSE ))
                WaitForSingleObject( timer, INFINITE );
            woke = qpc();
            us = (woke - wake_at) * 1e6 / freq;
            for (i = 0; i < 5 && us >= edges[i]; i++);
            over[i]++;
        }
        while ((now = qpc()) < target);
        ring[count % RING] = now;
        count++;
        us = (now - target) * 1e6 / freq;
        for (i = 0; i < 5 && us >= edges[i]; i++);
        late[i]++;

        if (count > 30 && now - last_fps >= freq / 2)
        {
            double fps;
            d = ring[(count - 1) % RING] - ring[(count - 31) % RING];
            fps = (double)freq * 30 / d;
            last_fps = now;
            snprintf( line, sizeof(line), "%.2f", fps );
            shown++;
            if (!strcmp( line, "60.00" )) exact++;
            if (fps < minfps) minfps = fps;
            if (fps > maxfps) maxfps = fps;
            fprintf( out, "fps %s\n", line );
        }
        /* the game's work after Present */
        d = qpc() + work_ms * freq / 1000;
        while (qpc() < d);
    }
    fprintf( out, "frames %lld resync %lld shown %lld exact60.00 %lld (%.1f%%) min %.2f max %.2f\n", count, resync, shown,
             exact, shown ? exact * 100.0 / shown : 0, minfps, maxfps );
    fprintf( out, "late(us) <10 %lld <42 %lld <200 %lld <1000 %lld <5000 %lld >=5000 %lld\n", late[0], late[1], late[2],
             late[3], late[4], late[5] );
    fprintf( out, "timer oversleep(us) <10 %lld <42 %lld <200 %lld <1000 %lld <5000 %lld >=5000 %lld\n", over[0], over[1],
             over[2], over[3], over[4], over[5] );
    if (out != stdout) fclose( out );
    return 0;
}
