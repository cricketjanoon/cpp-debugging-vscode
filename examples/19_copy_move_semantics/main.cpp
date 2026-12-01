// =====================================================================
//  EXAMPLE 19 - Copy and move semantics: tracing what really happens
// =====================================================================
//
//  WHY THIS NEEDS A DEBUGGER
//  -------------------------
//  "Is this a copy or a move?" is invisible in the source. The same
//  line `auto x = make_thing();` might be a copy, a move, or nothing at
//  all (copy elision). The difference shows up as a performance problem
//  or a use-after-move bug, not as a compile error.
//
//  The technique in this file: give every special member function a
//  print statement and a serial number, then put breakpoints on them.
//  The call stack at each breakpoint tells you exactly which line of
//  your code triggered it. This "instrumented type" trick is how you
//  answer copy/move questions definitively instead of guessing.
//
//  THE SIX SPECIAL MEMBERS
//      Thing()                        default constructor
//      Thing(const Thing&)            copy constructor
//      Thing(Thing&&)                 move constructor
//      Thing& operator=(const Thing&) copy assignment
//      Thing& operator=(Thing&&)      move assignment
//      ~Thing()                       destructor
//
//  THE RULE OF FIVE: if you write any of the destructor, copy ctor,
//  copy assignment, move ctor or move assignment, you almost certainly
//  need to think about all five.
//
//  THE RULE OF ZERO (what you should actually aim for): design classes
//  so that you need NONE of them. Let members (vector, string,
//  unique_ptr) handle resources, and the compiler generates all five
//  correctly.
//
//  THE TRAP THAT SURPRISES EVERYONE:
//      Declaring a destructor SUPPRESSES the implicit move constructor
//      and move assignment. Your class silently falls back to copying.
//      A class that was fast becomes slow because someone added a
//      logging destructor. You can see this happen in case 5.
//
//  WHAT "MOVED-FROM" MEANS
//      The standard says a moved-from object is in a "valid but
//      unspecified state". You may destroy it or assign to it. You may
//      NOT assume anything about its value. In practice libstdc++
//      leaves a moved-from std::string empty and a moved-from
//      std::vector empty - but that is not guaranteed and you must not
//      rely on it.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <utility>
#include <algorithm>

// ---------------------------------------------------------------------
//  An instrumented resource type. Every special member announces itself.
//  Copy this class into your own project whenever you need to answer
//  "where are all these copies coming from?".
// ---------------------------------------------------------------------
class Tracked {
public:
    static int next_id;
    static int copies;
    static int moves;

    explicit Tracked(std::string label = "anon", std::size_t payload = 1024)
        : id_(++next_id), label_(std::move(label)), data_(payload, 'x')
    {
        std::cout << "  [" << id_ << "] ctor         (" << label_ << ")\n";
    }

    // <<< BREAKPOINT >>> on the line below. When it hits, the CALL
    // STACK tells you exactly which line of your code caused a copy.
    Tracked(const Tracked& other)
        : id_(++next_id), label_(other.label_), data_(other.data_)   // deep copy
    {
        ++copies;
        std::cout << "  [" << id_ << "] COPY ctor    (from [" << other.id_
                  << "] " << label_ << ", " << data_.size() << " bytes)\n";
    }

    // <<< BREAKPOINT >>> here too, to see which lines move.
    Tracked(Tracked&& other) noexcept
        : id_(++next_id), label_(std::move(other.label_)),
          data_(std::move(other.data_))                              // steals
    {
        ++moves;
        other.moved_from_ = true;
        std::cout << "  [" << id_ << "] MOVE ctor    (from [" << other.id_
                  << "], source now has " << other.data_.size() << " bytes)\n";
    }

    Tracked& operator=(const Tracked& other)
    {
        if (this != &other) {
            ++copies;
            label_ = other.label_;
            data_  = other.data_;
            std::cout << "  [" << id_ << "] COPY assign  (from ["
                      << other.id_ << "])\n";
        }
        return *this;
    }

    Tracked& operator=(Tracked&& other) noexcept
    {
        if (this != &other) {
            ++moves;
            label_ = std::move(other.label_);
            data_  = std::move(other.data_);
            other.moved_from_ = true;
            std::cout << "  [" << id_ << "] MOVE assign  (from ["
                      << other.id_ << "])\n";
        }
        return *this;
    }

    ~Tracked()
    {
        std::cout << "  [" << id_ << "] dtor         ("
                  << (moved_from_ ? "moved-from" : label_) << ")\n";
    }

    const std::string& label() const { return label_; }
    std::size_t        size()  const { return data_.size(); }
    bool               moved_from() const { return moved_from_; }

    int          id_;
    std::string  label_;
    std::vector<char> data_;
    bool         moved_from_ = false;
};

int Tracked::next_id = 0;
int Tracked::copies  = 0;
int Tracked::moves   = 0;

static void banner(const char* s)
{
    std::cout << "\n=== " << s << " ===\n";
}

// ---------------------------------------------------------------------
//  CASE 1 - parameter passing. The most common source of silent copies.
// ---------------------------------------------------------------------
void by_value(Tracked t)         { std::cout << "    in by_value("
                                             << t.label() << ")\n"; }
void by_const_ref(const Tracked& t) { std::cout << "    in by_const_ref("
                                                << t.label() << ")\n"; }
void by_rvalue_ref(Tracked&& t)  { std::cout << "    in by_rvalue_ref("
                                             << t.label() << ")\n"; }

// ---------------------------------------------------------------------
//  CASE 2 - returning. Where copy elision does its magic.
// ---------------------------------------------------------------------
Tracked make_by_value()
{
    Tracked local("made-locally");
    return local;            // NRVO: usually constructed directly in the
                             // caller's storage. No copy, no move.
}

Tracked make_temporary()
{
    return Tracked("made-temporary");   // guaranteed elision since C++17
}

// ---------------------------------------------------------------------
//  CASE 5 - the destructor that kills your move constructor.
// ---------------------------------------------------------------------
class FastType {
public:
    std::vector<char> data = std::vector<char>(1024, 'f');
    // No user-declared destructor -> compiler generates move ctor.
};

class SlowType {
public:
    std::vector<char> data = std::vector<char>(1024, 's');
    ~SlowType() { /* just logging, surely harmless? */ }
    // A user-declared destructor SUPPRESSES the implicit move ctor.
    // Every "move" of this type is silently a COPY.
};

int main()
{
    banner("CASE 1: parameter passing");
    {
        Tracked a("original");

        std::cout << "  -- by_const_ref(a): expect NOTHING\n";
        by_const_ref(a);

        std::cout << "  -- by_value(a): expect a COPY\n";
        by_value(a);

        std::cout << "  -- by_value(std::move(a)): expect a MOVE\n";
        by_value(std::move(a));

        // <<< BREAKPOINT >>> here. `a` has been moved from.
        // In VARIABLES, expand `a`: data_ is empty, label_ is empty.
        // The object still EXISTS and is safe to destroy - but its
        // value is gone.
        std::cout << "  -- after move, a.size() = " << a.size()
                  << ", a.label() = '" << a.label() << "'\n";

        Tracked b("second");
        std::cout << "  -- by_rvalue_ref(std::move(b)): expect NOTHING\n";
        by_rvalue_ref(std::move(b));   // binds a reference; no move yet!
        std::cout << "     b.size() still = " << b.size()
                  << "  <-- an rvalue REFERENCE does not move anything\n";
    }

    banner("CASE 2: returning values (copy elision)");
    {
        std::cout << "  -- Tracked t1 = make_by_value(): expect ONE ctor only\n";
        Tracked t1 = make_by_value();

        std::cout << "  -- Tracked t2 = make_temporary(): expect ONE ctor only\n";
        Tracked t2 = make_temporary();

        std::cout << "  (no copies, no moves: the compiler built the object\n"
                     "   directly in the caller's storage. This is RVO/NRVO.)\n";

        // The anti-pattern: std::move on a return value DEFEATS elision.
        std::cout << "  -- `return std::move(local);` would force a MOVE\n"
                     "     where elision would have done nothing at all.\n"
                     "     Never write std::move on a return statement.\n";
    }

    banner("CASE 3: vector growth - copies vs moves");
    {
        std::vector<Tracked> v;
        std::cout << "  -- three push_backs with NO reserve:\n";
        v.push_back(Tracked("v1"));
        v.push_back(Tracked("v2"));   // reallocation: moves v1 across
        v.push_back(Tracked("v3"));   // reallocation again

        std::cout << "\n  copies so far: " << Tracked::copies
                  << ", moves so far: " << Tracked::moves << '\n';
        std::cout << "  (the MOVES are the reallocation copying elements\n"
                     "   to the new buffer. reserve(3) eliminates them.)\n";
    }

    banner("CASE 3b: the noexcept cliff");
    {
        std::cout << "  vector only MOVES elements during reallocation if\n"
                     "  the move constructor is noexcept. Otherwise it must\n"
                     "  COPY, to preserve the strong exception guarantee.\n"
                     "  Remove `noexcept` from Tracked's move ctor, rebuild,\n"
                     "  and watch every MOVE above turn into a COPY.\n"
                     "  This is the single most important `noexcept` in C++.\n";
        std::cout << "  is_nothrow_move_constructible<Tracked> = "
                  << std::is_nothrow_move_constructible<Tracked>::value << '\n';
    }

    banner("CASE 4: emplace_back vs push_back");
    {
        std::vector<Tracked> v;
        v.reserve(4);

        std::cout << "  -- push_back(Tracked(\"p\")): ctor + MOVE\n";
        v.push_back(Tracked("p"));

        std::cout << "  -- emplace_back(\"e\"): ctor only, constructed in place\n";
        v.emplace_back("e");
    }

    banner("CASE 5: a destructor silently disables moves");
    {
        std::cout << "  FastType: move ctor generated?  "
                  << std::is_move_constructible<FastType>::value
                  << "  nothrow? "
                  << std::is_nothrow_move_constructible<FastType>::value << '\n';
        std::cout << "  SlowType: move ctor generated?  "
                  << std::is_move_constructible<SlowType>::value
                  << "  nothrow? "
                  << std::is_nothrow_move_constructible<SlowType>::value << '\n';
        std::cout << "  Both report 'move constructible' - because COPY\n"
                     "  construction satisfies it. The nothrow line is the\n"
                     "  one that tells you the truth.\n";
    }

    banner("CASE 6: use-after-move");
    {
        std::string src = "a long string that will not fit in the SSO buffer";
        std::string dst = std::move(src);

        // <<< BREAKPOINT >>> here. Inspect `src` and `dst`.
        // libstdc++ leaves src empty. That is NOT guaranteed by the
        // standard - only "valid but unspecified".
        std::cout << "  after move: src=\"" << src << "\" (size " << src.size()
                  << "), dst=\"" << dst << "\"\n";

        src = "reassigned";     // legal: assigning to a moved-from object
        std::cout << "  after reassignment: src=\"" << src << "\"\n";

        std::vector<int> vsrc{ 1, 2, 3 };
        std::vector<int> vdst = std::move(vsrc);
        std::cout << "  moved-from vector size = " << vsrc.size()
                  << " (libstdc++ empties it; do not rely on this)\n";
    }

    std::cout << "\n=== totals: " << Tracked::copies << " copies, "
              << Tracked::moves << " moves ===\n";
    return 0;
}
