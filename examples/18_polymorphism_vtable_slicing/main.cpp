// =====================================================================
//  EXAMPLE 18 - Polymorphism: vtables, dynamic type, slicing, and the
//               missing virtual destructor
// =====================================================================
//
//  HOW VIRTUAL FUNCTIONS WORK
//  --------------------------
//  Every class with at least one virtual function gets a hidden table
//  of function pointers - the VTABLE - one per virtual function, built
//  once at compile time and shared by all instances.
//
//  Every OBJECT of such a class gets a hidden pointer as its first
//  member: the VPTR, pointing at its class's vtable.
//
//      Shape*  p  ---->  +------------------+
//                        | __vptr  ---------|----> vtable for Circle
//                        | (base members)   |      [0] Circle::~Circle
//                        | (derived members)|      [1] Circle::area
//                        +------------------+      [2] Circle::name
//
//  A virtual call `p->area()` compiles to roughly:
//      load  vptr from *p
//      load  function pointer at vtable[1]
//      call  it
//
//  CONSEQUENCES YOU CAN SEE IN THE DEBUGGER
//
//   1. The object knows its own type at runtime. The debugger reads the
//      vptr and tells you "this Shape* actually points at a Circle".
//      Turn this on with:  set print object on
//
//   2. sizeof(Derived) includes 8 bytes for the vptr on x86-64.
//
//   3. Slicing: copying a Derived into a Base COPIES ONLY THE BASE
//      PART, and the vptr of the destination stays Base's. The object
//      silently becomes a Base. No warning, no error.
//
//   4. Calling a virtual function from a constructor or destructor uses
//      the vtable of the class currently being constructed, NOT the
//      final type - because the derived part does not exist yet.
//
//   5. Deleting a Derived through a Base* with a non-virtual destructor
//      is undefined behaviour: the derived destructor never runs and
//      the wrong amount of memory is freed.
//
//   6. A corrupted vptr (buffer overflow onto the start of an object,
//      or a use-after-free) makes a virtual call jump into nowhere:
//      SIGSEGV or SIGILL inside what looks like a normal method call.
//      Always check the vptr when a virtual call crashes.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <typeinfo>
#include <cmath>

// ---------------------------------------------------------------------
//  A deliberately flawed hierarchy: note the NON-virtual destructor.
// ---------------------------------------------------------------------
class Shape {
public:
    Shape(std::string name) : name_(std::move(name))
    {
        // BUG 4 territory: this calls Shape::describe(), never the
        // derived override, because the derived part does not exist yet.
        std::cout << "    Shape ctor: describe() -> " << describe() << '\n';
    }

    // BUG 5: NOT virtual. Deleting a Circle through a Shape* is UB.
    ~Shape() { std::cout << "    ~Shape(" << name_ << ")\n"; }

    virtual double      area() const        { return 0.0; }
    virtual std::string describe() const    { return "generic shape"; }
    const std::string&  name() const        { return name_; }

protected:
    std::string name_;
};

class Circle : public Shape {
public:
    explicit Circle(double r) : Shape("circle"), radius_(r)
    {
        std::cout << "    Circle ctor: describe() -> " << describe() << '\n';
    }
    ~Circle() { std::cout << "    ~Circle(r=" << radius_ << ")\n"; }

    double      area() const override     { return M_PI * radius_ * radius_; }
    std::string describe() const override { return "circle r=" + std::to_string(radius_); }

    double radius_;
};

class Rectangle : public Shape {
public:
    Rectangle(double w, double h) : Shape("rectangle"), w_(w), h_(h) {}
    ~Rectangle() { std::cout << "    ~Rectangle\n"; }

    double      area() const override     { return w_ * h_; }
    std::string describe() const override { return "rect " + std::to_string(w_)
                                                   + "x" + std::to_string(h_); }
    // A member the base does not have - lost on slicing.
    std::vector<double> extra_data{ 1.0, 2.0, 3.0 };

    double w_, h_;
};

// ---------------------------------------------------------------------
//  BUG 1 - SLICING. Taking the parameter by VALUE instead of by
//  reference silently truncates the object.
// ---------------------------------------------------------------------
void print_area_sliced(Shape s)              // <-- BUG: by value
{
    // <<< BREAKPOINT >>> here.
    // In VARIABLES, `s` is a Shape, not a Circle. The derived data is
    // gone. In the DEBUG CONSOLE:
    //      -exec p s
    //      -exec p typeid(s).name()
    //      -exec set print object on
    //      -exec p s
    std::cout << "    by value : " << s.describe()
              << "  area=" << s.area() << '\n';
}

void print_area_correct(const Shape& s)      // <-- correct: by reference
{
    std::cout << "    by ref   : " << s.describe()
              << "  area=" << s.area() << '\n';
}

// ---------------------------------------------------------------------
//  BUG 2 - slicing into a container. Extremely common.
// ---------------------------------------------------------------------
void bug_container_slicing()
{
    std::cout << "\n--- BUG 2: a vector<Shape> slices everything ---\n";

    std::vector<Shape> shapes;       // <-- BUG: stores Shape BY VALUE
    shapes.push_back(Circle(2.0));   // the Circle part is discarded
    shapes.push_back(Rectangle(3.0, 4.0));

    // <<< BREAKPOINT >>> here. Expand `shapes` - every element is a
    // plain Shape. The radius and the width/height are simply gone.
    double total = 0;
    for (const Shape& s : shapes) total += s.area();
    std::cout << "    total area from vector<Shape>      = " << total
              << "   (should be ~24.6)\n";

    // The fix: store pointers, so the objects keep their real type.
    std::vector<std::unique_ptr<Shape>> correct;
    correct.push_back(std::make_unique<Circle>(2.0));
    correct.push_back(std::make_unique<Rectangle>(3.0, 4.0));

    double total2 = 0;
    for (const auto& p : correct) total2 += p->area();
    std::cout << "    total area from vector<unique_ptr> = " << total2 << '\n';
}

// ---------------------------------------------------------------------
//  BUG 3 - deleting through a base pointer with a non-virtual dtor.
// ---------------------------------------------------------------------
void bug_missing_virtual_dtor()
{
    std::cout << "\n--- BUG 3: non-virtual destructor ---\n";

    Shape* p = new Circle(5.0);

    // <<< BREAKPOINT >>> on the delete.
    // Watch the console: only ~Shape runs. ~Circle never does. For a
    // class holding a std::string or a file handle, that is a leak.
    // With -fsanitize=address you get:
    //   "new-delete-type-mismatch ... object passed to delete has wrong
    //    type" - ASan catches this specific bug beautifully.
    std::cout << "    deleting Circle through Shape*:\n";
    delete p;
    std::cout << "    (notice ~Circle did NOT run)\n";
}

// ---------------------------------------------------------------------
//  BUG 6 - a corrupted vptr. What a vtable crash looks like.
// ---------------------------------------------------------------------
void bug_corrupted_vptr()
{
    std::cout << "\n--- BUG 6: corrupted vptr ---\n";

    Circle* c = new Circle(1.0);

    // The vptr is the first 8 bytes of the object on the Itanium ABI
    // (which Linux/x86-64 uses). Look at it:
    //
    // <<< BREAKPOINT >>> here, then in the DEBUG CONSOLE:
    //      -exec p *(void**)c
    //      -exec info symbol *(void**)c     -> "vtable for Circle + 16"
    //      -exec x/4a *(void**)c            -> the function pointers
    //      -exec p c->_vptr.Shape           -> GDB's own name for it
    std::cout << "    vptr = " << *reinterpret_cast<void**>(c) << '\n';
    std::cout << "    area() = " << c->area() << '\n';

    // Simulate a buffer overflow landing on the object's first bytes.
    std::cout << "    corrupting the vptr...\n";
    *reinterpret_cast<void**>(c) = reinterpret_cast<void*>(0xDEADBEEF);

    std::cout << "    (uncomment the call below to crash in a vtable dispatch)\n";
    // std::cout << c->area() << '\n';     // SIGSEGV with a nonsense stack

    // Put it back so we can clean up.
    // (In reality you would not be able to - which is the point.)
    std::cout << "    leaking it deliberately; a corrupted object cannot\n"
                 "    be safely destroyed.\n";
}

int main()
{
    std::cout << "=== object layout ===\n";
    std::cout << "  sizeof(Shape)     = " << sizeof(Shape)     << '\n';
    std::cout << "  sizeof(Circle)    = " << sizeof(Circle)    << '\n';
    std::cout << "  sizeof(Rectangle) = " << sizeof(Rectangle) << '\n';
    std::cout << "  (the first 8 bytes of each are the vptr)\n";

    std::cout << "\n=== construction order (watch describe()) ===\n";
    Circle c(3.0);

    std::cout << "\n--- BUG 1: slicing on a by-value parameter ---\n";
    std::cout << "  the SAME object, two ways:\n";
    print_area_correct(c);     // polymorphic: calls Circle::area
    print_area_sliced(c);      // sliced:      calls Shape::area

    bug_container_slicing();
    bug_missing_virtual_dtor();
    bug_corrupted_vptr();

    std::cout << "\n=== dynamic type inspection ===\n";
    Shape* base = &c;
    std::cout << "  static type of `base`  : Shape*\n";
    std::cout << "  typeid(*base).name()   : " << typeid(*base).name() << '\n';
    std::cout << "  dynamic_cast<Circle*>  : "
              << (dynamic_cast<Circle*>(base) ? "succeeds" : "fails") << '\n';
    std::cout << "  dynamic_cast<Rectangle*>: "
              << (dynamic_cast<Rectangle*>(base) ? "succeeds" : "fails") << '\n';
    return 0;
}
