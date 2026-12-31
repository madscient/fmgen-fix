// 試験の道具に共通の、端末の準備

#ifndef FMGEN_FIX_TEST_CONSOLE_H
#define FMGEN_FIX_TEST_CONSOLE_H

#include <windows.h>

// 出力を UTF-8 にする。コードページは端末に残るので、終わるときに戻す。
// 落ちたときは、ダイアログを出して止まらずに終わる。
class Console
{
public:
    Console() : m_cp(GetConsoleOutputCP())
    {
        SetConsoleOutputCP(CP_UTF8);
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    }
    ~Console() { SetConsoleOutputCP(m_cp); }
private:
    UINT m_cp;
};

#endif
