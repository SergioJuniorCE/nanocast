// Returns freed heap pages and trims the working set when Tinycast goes idle (palette hidden, window closed).
#pragma once
#include <windows.h>
#include <malloc.h>

namespace idletrim {

inline void release() {
    _heapmin();
    HeapCompact(GetProcessHeap(), 0);
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

}  // namespace idletrim
