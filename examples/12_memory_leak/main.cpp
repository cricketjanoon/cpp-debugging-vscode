// =====================================================================
//  EXAMPLE 12 - Memory leaks: finding what was never freed
// =====================================================================
//
//  A LEAK IS NOT A CRASH. THAT IS WHAT MAKES IT DANGEROUS.
//  A leaking program behaves perfectly for hours. Then RSS climbs past
//  the container limit and the OOM killer sends SIGKILL - a signal you
//  cannot catch, with no core dump, no stack, no message beyond a line
//  in dmesg. The "bug report" is "the service restarted at 3am".
//
//  THE VOCABULARY (Valgrind's categories - learn these, they matter)
//
//    DEFINITELY LOST   no pointer to the block exists anywhere. A real
//                      leak. Fix these.
//
//    INDIRECTLY LOST   the block is reachable only from a definitely-
//                      lost block (e.g. the children of a leaked tree
//                      node). Fix the parent and these disappear.
//
//    POSSIBLY LOST     a pointer exists but points into the MIDDLE of
//                      the block, not its start. Usually an interior
//                      pointer or a custom allocator. Investigate, but
//                      it is often benign.
//
//    STILL REACHABLE   a pointer still exists at exit. Not a leak in the
//                      "lost" sense - typically a global cache or a
//                      singleton. Harmless at exit; a real problem if it
//                      grows without bound while running.
//
//  THE THREE SHAPES OF LEAK IN PRACTICE
//
//    1. FORGOTTEN DELETE   the textbook case, rare in good modern code
//    2. EARLY RETURN       allocate, then return/throw before the
//                          delete. Every error path is a leak unless
//                          RAII cleans up for you. THIS IS THE COMMON ONE.
//    3. UNBOUNDED GROWTH   nothing is "lost" - a cache or vector simply
//                          never forgets. Tools say "still reachable"
//                          and you must notice it yourself.
//
//  THE TOOLS
//    LeakSanitizer  (part of ASan, or -fsanitize=leak alone) - fast,
//                   runs at exit, gives you the allocation stack.
//    Valgrind memcheck - no rebuild needed, categorises as above.
//    Watching RSS over time - the only one that finds shape 3.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <cstring>
#include <cstdlib>
#include <stdexcept>
#include <unistd.h>

// ---------------------------------------------------------------------
//  Read this process's own memory usage. The field we want is VmRSS:
//  Resident Set Size - physical memory actually occupied right now.
//  Printing it periodically is the cheapest leak detector that exists
//  and works in production where you cannot attach anything.
// ---------------------------------------------------------------------
static long current_rss_kb()
{
    FILE* f = std::fopen("/proc/self/status", "r");
    if (!f) return -1;
    char line[256];
    long kb = -1;
    while (std::fgets(line, sizeof line, f)) {
        if (std::strncmp(line, "VmRSS:", 6) == 0) {
            kb = std::strtol(line + 6, nullptr, 10);
            break;
        }
    }
    std::fclose(f);
    return kb;
}

// ---------------------------------------------------------------------
//  SHAPE 1 - the forgotten delete.
// ---------------------------------------------------------------------
void leak_forgotten_delete()
{
    std::cout << "\n--- SHAPE 1: forgotten delete ---\n";
    for (int i = 0; i < 100; ++i) {
        int* block = new int[1024];      // 4 KB each
        block[0] = i;
        // ... work ...
        // BUG: no delete[] block;
        (void)block;
    }
    std::cout << "  leaked 100 * 4 KB = 400 KB\n";
}

// ---------------------------------------------------------------------
//  SHAPE 2 - the early return. The one that actually ships.
//
//  The happy path frees correctly. The ERROR paths do not. Error paths
//  are rarely tested, so the leak only appears when something else goes
//  wrong - which is exactly when you can least afford it.
// ---------------------------------------------------------------------
struct Record { int id; char payload[1024]; };

bool process_record_leaky(int id, std::string& out_error)
{
    Record* r = new Record();
    r->id = id;
    std::memset(r->payload, 'x', sizeof r->payload);

    // <<< BREAKPOINT >>> on the next line, with the condition `id % 7 == 0`
    // to jump straight to a failing iteration and watch it return
    // without freeing.
    if (id % 7 == 0) {
        out_error = "record " + std::to_string(id) + " rejected";
        return false;                  // <-- BUG: r leaks on this path
    }

    if (id % 11 == 0) {
        // An exception is just another early return, and leaks the same
        // way. Only RAII survives this.
        try {
            throw std::runtime_error("validation failed");
        } catch (const std::exception& e) {
            out_error = e.what();
            return false;              // <-- BUG: r leaks here too
        }
    }

    delete r;                          // only the happy path gets here
    return true;
}

// The RAII version. Note how you cannot leak even if you try: every
// return, every throw, every path runs the destructor.
bool process_record_safe(int id, std::string& out_error)
{
    auto r = std::make_unique<Record>();
    r->id = id;
    std::memset(r->payload, 'x', sizeof r->payload);

    if (id % 7 == 0)  { out_error = "rejected";  return false; }
    if (id % 11 == 0) { out_error = "validation"; return false; }
    return true;
}

// ---------------------------------------------------------------------
//  SHAPE 3 - unbounded growth. Nothing is lost; nothing is forgotten.
//  Valgrind will call this "still reachable" and you will have to
//  recognise it yourself.
// ---------------------------------------------------------------------
class SessionCache {
public:
    void put(const std::string& key, const std::string& value)
    {
        // BUG: no eviction, no TTL, no size limit. Correct, and fatal.
        cache_[key] = value;
    }
    std::size_t size() const { return cache_.size(); }
private:
    std::map<std::string, std::string> cache_;
};

static SessionCache g_cache;

// Each round uses FRESH keys, exactly like real session ids. Nothing is
// ever evicted, so the map grows forever.
static long g_session_counter = 0;

void grow_cache(int n)
{
    for (int i = 0; i < n; ++i)
        g_cache.put("session-" + std::to_string(g_session_counter++),
                    std::string(1024, 'v'));
}

int main()
{
    std::cout << "RSS at start: " << current_rss_kb() << " KB\n";

    leak_forgotten_delete();
    std::cout << "RSS after shape 1: " << current_rss_kb() << " KB\n";

    std::cout << "\n--- SHAPE 2: early-return leaks ---\n";
    std::string err;
    int rejected = 0;
    for (int i = 1; i <= 20000; ++i) {
        if (!process_record_leaky(i, err)) ++rejected;
    }
    std::cout << "  " << rejected << " records rejected, each leaking "
              << sizeof(Record) << " bytes = "
              << (rejected * sizeof(Record) / 1024) << " KB\n";
    std::cout << "RSS after shape 2: " << current_rss_kb() << " KB\n";

    // The same workload with RAII - watch RSS stay flat.
    for (int i = 1; i <= 20000; ++i) process_record_safe(i, err);
    std::cout << "RSS after the SAFE version: " << current_rss_kb() << " KB\n";

    std::cout << "\n--- SHAPE 3: unbounded cache growth ---\n";
    for (int round = 1; round <= 5; ++round) {
        grow_cache(2000);
        std::cout << "  round " << round
                  << ": cache entries=" << g_cache.size()
                  << "  RSS=" << current_rss_kb() << " KB\n";
    }
    std::cout << "  Nothing here is 'lost'. It is all reachable. It is\n"
                 "  still a leak, and no memory tool will call it one.\n";

    std::cout << "\nNow run this under LeakSanitizer or Valgrind. See README.\n";
    return 0;
}
