// =====================================================================
//  EXAMPLE 17 - Iterator invalidation, and libstdc++ debug mode
// =====================================================================
//
//  AN ITERATOR IS A POINTER WITH A COSTUME
//  ---------------------------------------
//  For std::vector it literally is a raw pointer (or a thin wrapper).
//  For std::map it is a pointer to a tree node. Either way it refers to
//  memory the container owns, and the container is free to move or free
//  that memory whenever you modify it.
//
//  When that happens, the iterator still holds the old address. It does
//  not know it is dead. Using it is undefined behaviour and, as usual,
//  usually "works" - which is how this bug reaches production.
//
//  THE RULES - memorise this table, you will use it weekly
//
//   vector / string
//      push_back, insert, resize, reserve, emplace_back:
//          if size() would exceed capacity() -> EVERYTHING invalidated
//          otherwise -> iterators at and after the insertion point
//      erase -> iterators at and after the erased element
//      clear -> everything
//
//   deque
//      insert/erase in the middle -> everything
//      push_front/push_back -> all ITERATORS invalidated,
//                              but references to elements stay valid (!)
//      pop_front/pop_back -> only the erased element
//
//   list / forward_list
//      only iterators to the erased element. Splice, insert: nothing.
//
//   map / set / multimap / multiset
//      only iterators to the erased element. Insert invalidates nothing.
//
//   unordered_map / unordered_set
//      rehash (which insert can trigger) -> all ITERATORS invalidated,
//          but REFERENCES and pointers to elements stay valid
//      erase -> only that element
//
//  THE META-RULE: if you are modifying a container while iterating it,
//  stop and look the rules up. Every time. Nobody remembers them all.
//
//  THE TOOL: -D_GLIBCXX_DEBUG
//  libstdc++ ships a checked mode. Recompile with that macro and every
//  iterator carries a back-pointer to its container and a registration
//  in a list; invalidation is detected and the program aborts with a
//  precise English message instead of silently corrupting data.
//  Costs a lot of performance. Use it in debug builds and tests.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <deque>
#include <list>
#include <map>
#include <set>
#include <unordered_map>
#include <algorithm>

struct Task {
    int         id;
    std::string name;
    bool        done;
};

static void dump(const char* label, const std::vector<Task>& v)
{
    std::cout << "  " << label << " [" << v.size() << "]: ";
    for (const Task& t : v) std::cout << t.id << (t.done ? "* " : " ");
    std::cout << '\n';
}

// ---------------------------------------------------------------------
//  BUG 1 - push_back while holding an iterator.
// ---------------------------------------------------------------------
void bug_push_back_invalidates()
{
    std::cout << "\n--- BUG 1: push_back invalidates iterators ---\n";

    std::vector<Task> tasks{ {1,"wake",false}, {2,"code",false} };
    tasks.reserve(3);                      // capacity 3

    auto it = tasks.begin();               // points into the buffer

    // <<< BREAKPOINT >>> here. WATCH:
    //      tasks.size()
    //      tasks.capacity()
    //      tasks.data()
    //      &*it
    //      tasks.data() == &*it
    std::cout << "  before: data=" << static_cast<void*>(tasks.data())
              << " &*it=" << static_cast<void*>(&*it)
              << " size=" << tasks.size()
              << " cap=" << tasks.capacity() << '\n';

    tasks.push_back({ 3, "eat", false });  // still within capacity: OK
    std::cout << "  after push #3 (within capacity): data="
              << static_cast<void*>(tasks.data()) << " - unchanged\n";

    tasks.push_back({ 4, "sleep", false }); // EXCEEDS capacity -> realloc

    // <<< BREAKPOINT >>> here. tasks.data() changed; `it` did not.
    std::cout << "  after push #4 (realloc):        data="
              << static_cast<void*>(tasks.data())
              << " &*it=" << static_cast<void*>(&*it) << "  <-- STALE\n";

    std::cout << "  reading through the stale iterator: id="
              << it->id << "   (undefined behaviour)\n";
}

// ---------------------------------------------------------------------
//  BUG 2 - erasing inside a range-based for loop.
//  This is the one everybody writes once.
// ---------------------------------------------------------------------
void bug_erase_during_iteration()
{
    std::cout << "\n--- BUG 2: erase while iterating ---\n";

    std::vector<Task> tasks{
        {1,"a",false}, {2,"b",true}, {3,"c",true}, {4,"d",false}, {5,"e",true}
    };
    dump("before", tasks);

    // The broken version, written out so you can step it.
    // A range-for is exactly this loop under the hood - which is why a
    // range-for with erase inside it is unfixable: you cannot reassign
    // the hidden iterator.
    for (auto it = tasks.begin(); it != tasks.end(); ++it) {
        // <<< BREAKPOINT >>> here, with the condition `it->done`.
        if (it->done) {
            tasks.erase(it);        // BUG: `it` is now invalid...
            // ...and then ++it at the top of the loop advances a dead
            // iterator. Adjacent `done` entries get skipped, and the
            // end condition can be jumped over entirely.
        }
    }
    dump("after (broken)", tasks);
    std::cout << "  note: task 3 survived - erase skipped it\n";

    // ---- the three correct ways -------------------------------------

    // (a) erase returns the next valid iterator. Use it.
    std::vector<Task> t2{
        {1,"a",false}, {2,"b",true}, {3,"c",true}, {4,"d",false}, {5,"e",true}
    };
    for (auto it = t2.begin(); it != t2.end(); ) {
        if (it->done) it = t2.erase(it);    // reassign!
        else          ++it;
    }
    dump("after (erase-returns-next)", t2);

    // (b) erase-remove idiom: one pass, no invalidation worries.
    std::vector<Task> t3{
        {1,"a",false}, {2,"b",true}, {3,"c",true}, {4,"d",false}, {5,"e",true}
    };
    t3.erase(std::remove_if(t3.begin(), t3.end(),
                            [](const Task& t){ return t.done; }),
             t3.end());
    dump("after (erase-remove)", t3);

    // (c) C++20: std::erase_if(t3, pred) - one line, no idiom to learn.
}

// ---------------------------------------------------------------------
//  BUG 3 - erasing from a map during iteration (the pre-C++11 trap).
// ---------------------------------------------------------------------
void bug_map_erase()
{
    std::cout << "\n--- BUG 3: erasing from a map while iterating ---\n";

    std::map<int, std::string> cache{
        {1,"one"}, {2,"two"}, {3,"three"}, {4,"four"}, {5,"five"}
    };

    // Correct for C++11 and later: erase returns the next iterator.
    for (auto it = cache.begin(); it != cache.end(); ) {
        if (it->first % 2 == 0) it = cache.erase(it);
        else                    ++it;
    }

    std::cout << "  after removing even keys: ";
    for (const auto& kv : cache) std::cout << kv.first << "=" << kv.second << " ";
    std::cout << '\n';

    // The pre-C++11 idiom you will still see in old code, and which is
    // correct for map but WRONG for vector:
    //      cache.erase(it++);
    // It increments first, then erases the old position. Fine for node-
    // based containers only.
}

// ---------------------------------------------------------------------
//  BUG 4 - the subtle one: unordered_map rehash.
//  References survive; iterators do not.
// ---------------------------------------------------------------------
void bug_unordered_rehash()
{
    std::cout << "\n--- BUG 4: unordered_map rehash ---\n";

    std::unordered_map<int, std::string> um;
    um.reserve(4);
    um[1] = "one";
    um[2] = "two";

    auto  it  = um.find(1);
    std::string& ref = um[1];        // a REFERENCE to the mapped value

    std::cout << "  before: bucket_count=" << um.bucket_count()
              << " load_factor=" << um.load_factor() << '\n';

    // <<< BREAKPOINT >>> here. WATCH:
    //      um.bucket_count()
    //      um.load_factor()
    //      um.max_load_factor()
    for (int i = 3; i < 40; ++i) um[i] = "filler";   // forces rehash

    std::cout << "  after:  bucket_count=" << um.bucket_count()
              << " load_factor=" << um.load_factor() << '\n';

    // `ref` is STILL VALID - unordered containers keep nodes in place.
    std::cout << "  reference still valid: " << ref << "  (guaranteed)\n";
    // `it` is NOT valid - iterators are invalidated by rehash.
    std::cout << "  iterator is invalid after rehash (do not use `it`)\n";
    (void)it;
}

// ---------------------------------------------------------------------
//  BUG 5 - self-referencing insert. Beautifully subtle.
// ---------------------------------------------------------------------
void bug_self_reference()
{
    std::cout << "\n--- BUG 5: push_back(v[0]) ---\n";

    std::vector<std::string> v{ "the-first-element-is-fairly-long" };
    v.reserve(1);                    // capacity exactly 1

    // v[0] is a reference INTO the buffer. push_back reallocates, frees
    // the old buffer, and then copies from... the freed buffer.
    //
    // In practice libstdc++ handles the simple case, but variants of
    // this (push_back(v.back()), insert(it, *it)) are a real bug source.
    // <<< BREAKPOINT >>> here and step into push_back if you are curious.
    v.push_back(v[0]);

    std::cout << "  v[0]=\"" << v[0] << "\"\n  v[1]=\"" << v[1] << "\"\n";
    std::cout << "  (if v[1] is empty or garbage, you saw the bug)\n";
}

int main()
{
    bug_push_back_invalidates();
    bug_erase_during_iteration();
    bug_map_erase();
    bug_unordered_rehash();
    bug_self_reference();

    std::cout << "\nNow rebuild with -D_GLIBCXX_DEBUG. See README.\n";
    return 0;
}
