// =====================================================================
//  EXAMPLE 07 - Null, wild and dangling pointers: reading a crash
// =====================================================================
//
//  WHEN A C++ PROGRAM "CRASHES" ON LINUX
//  -------------------------------------
//  It does not crash. It receives a SIGNAL from the kernel, and the
//  default action for that signal is to kill it. The important ones:
//
//    SIGSEGV (11)  you touched memory you are not allowed to touch,
//                  or that is not mapped at all
//    SIGBUS  (7)   the address was mapped but unusable (bad alignment,
//                  truncated mmap'd file)
//    SIGFPE  (8)   integer divide by zero (NOT floating point - see ex 15)
//    SIGABRT (6)   abort() - thrown by assert, std::terminate,
//                  the allocator detecting heap corruption, sanitizers
//    SIGILL  (4)   illegal instruction - usually a jump through a
//                  corrupted function pointer or vtable
//
//  UNDER A DEBUGGER NOTHING IS KILLED. GDB intercepts the signal and
//  stops the process with everything still alive: your stack, your
//  locals, your heap. The crash becomes a breakpoint you did not have
//  to set. This is why "run it in the debugger" is the first thing any
//  experienced engineer does with a crash report.
//
//  THE THREE WAYS A POINTER GOES WRONG
//
//    NULL      ptr == nullptr. Dereferencing reads address 0 (plus the
//              member offset). Page zero is deliberately never mapped,
//              so this ALWAYS faults - which makes null the *friendly*
//              bug. You get an instant, reproducible crash.
//
//    WILD      ptr was never initialised. It holds whatever bytes were
//              on the stack. It might fault, or it might point at a
//              perfectly valid object you then corrupt. Much worse
//              than null.
//
//    DANGLING  ptr was valid, then the object died (delete / free /
//              scope exit / container reallocation). The memory is
//              still mapped, so reading it usually works and returns
//              stale or recycled data. The WORST of the three: silent,
//              intermittent, and it blames innocent code.
//
//  HOW TO TELL THEM APART IN THE DEBUGGER - look at the pointer value:
//    0x0                      null
//    0x00000000000000nn       null + member offset (a struct field)
//    0x7fff...                a stack address (plausible, maybe dangling)
//    0x55... / 0x...eb0       a heap address (plausible, maybe freed)
//    0xbebebebe / 0x5a5a...   a debug fill pattern - freed or uninitialised
//    0x1 / 0xffff.../ nonsense  wild garbage
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <csignal>

struct Session {
    int         id;
    std::string user;
    int         request_count;

    void touch() { ++request_count; }
    int  get_id() const { return id; }
};

// ---------------------------------------------------------------------
//  CASE 1 - the honest null. Classic "lookup returned nothing and the
//  caller forgot to check".
// ---------------------------------------------------------------------
Session* find_session(std::vector<Session>& sessions, int id)
{
    for (Session& s : sessions) {
        if (s.id == id) return &s;
    }
    return nullptr;         // <-- callers forget this exists
}

void case_null(std::vector<Session>& sessions)
{
    std::cout << "\n--- CASE 1: null pointer ---\n";

    Session* s = find_session(sessions, 4242);   // not present

    // <<< BREAKPOINT >>> on the next line.
    // In VARIABLES, `s` shows 0x0. The crash is one F10 away and you
    // can see it coming. That is what a good breakpoint feels like.
    std::cout << "about to dereference s = " << static_cast<void*>(s) << '\n';

    // Crash site. When this faults, VS Code stops here and shows a
    // notification: "Exception has occurred: SIGSEGV. Segmentation
    // fault". The CALL STACK still has case_null -> main.
    s->touch();

    std::cout << "never reached\n";
}

// ---------------------------------------------------------------------
//  CASE 2 - the wild pointer. Never initialised.
// ---------------------------------------------------------------------
void case_wild()
{
    std::cout << "\n--- CASE 2: wild (uninitialised) pointer ---\n";

    // Some bytes on the stack we will "accidentally" inherit.
    {
        long decoy[8];
        for (int i = 0; i < 8; ++i) decoy[i] = 0x1122334455667788L + i;
        (void)decoy;
    }

    Session* s;                 // <-- NOT initialised. GCC warns: heed it.

    // <<< BREAKPOINT >>> here. Look at `s` in VARIABLES before the line
    // below runs. It is not 0 - it is leftover stack junk. THAT is what
    // makes wild pointers worse than null ones: the value looks real.
    std::cout << "wild s = " << static_cast<void*>(s) << '\n';

    // Guarded so the tutorial can continue. Remove the guard to feel it.
    if (reinterpret_cast<unsigned long>(s) > 0x1000) {
        std::cout << "(not dereferencing - uncomment below to crash)\n";
        // s->touch();
    }
}

// ---------------------------------------------------------------------
//  CASE 3 - the dangling heap pointer (use after free).
//  This one usually does NOT crash, which is the entire lesson.
// ---------------------------------------------------------------------
void case_dangling_heap()
{
    std::cout << "\n--- CASE 3: dangling heap pointer ---\n";

    Session* s = new Session{ 7, "alice", 0 };

    // <<< BREAKPOINT >>> here. Note the address in `s`, e.g. 0x41eeb0.
    std::cout << "alive:  s=" << static_cast<void*>(s)
              << " id=" << s->id << " user=" << s->user << '\n';

    delete s;
    // `s` still holds the SAME address. delete does not change it.
    // That is why `delete p; p = nullptr;` is a real habit, not noise.

    // <<< BREAKPOINT >>> here too. In VARIABLES, `s` is unchanged.
    // Expand it: you may still see id=7, user="alice" - the bytes have
    // not been reused YET. Or you may see garbage. It depends on what
    // the allocator did in between, which is why this bug is
    // intermittent and why it reproduces "only in production".
    std::cout << "freed:  s=" << static_cast<void*>(s) << '\n';
    std::cout << "reading freed memory: id=" << s->id << '\n';   // UB

    // Force the allocator to recycle that block, then look again.
    std::vector<Session*> churn;
    for (int i = 0; i < 64; ++i)
        churn.push_back(new Session{ 1000 + i, "recycled", i });

    // <<< BREAKPOINT >>> here. Inspect *s again. The fields now belong
    // to a DIFFERENT object. Your `s` is silently aliasing someone
    // else's data; writing through it corrupts them.
    std::cout << "after churn, s->id = " << s->id
              << " (was 7; if it changed, the block was reused)\n";

    for (Session* p : churn) delete p;
}

// ---------------------------------------------------------------------
//  CASE 4 - null + member offset. Reading the fault address is a skill.
// ---------------------------------------------------------------------
struct Big {
    char   padding[4096];
    int    important;
};

void case_null_offset()
{
    std::cout << "\n--- CASE 4: null plus a big member offset ---\n";
    Big* b = nullptr;

    // The faulting address will be 0x1000 (4096), not 0x0. When a crash
    // report says "SIGSEGV at 0x1000" your first thought should be
    // "a null pointer with a 4096-byte member offset", not "random".
    std::cout << "(uncomment the next line to see a fault at 0x1000)\n";
    // std::cout << b->important << '\n';
    (void)b;
}

int main()
{
    std::vector<Session> sessions{
        { 1, "alice", 0 }, { 2, "bob", 0 }, { 3, "carol", 0 }
    };

    case_wild();
    case_dangling_heap();
    case_null_offset();

    // Deliberately last: it ends the program.
    case_null(sessions);

    std::cout << "not reached\n";
    return 0;
}
