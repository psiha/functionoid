// Compiled twice: as it is, which has to work, and with OTHER_SIGNATURE
// defined, which must not compile (see CMakeLists.txt): the target of the source
// would be called with a signature that is not its own.

#include <psi/functionoid/functionoid.hpp>

namespace {

struct other_traits : psi::functionoid::default_traits
{
    using empty_handler = psi::functionoid::throw_on_empty;
};

#ifdef OTHER_SIGNATURE
using source_signature = double( double );
double target( double const value ) { return value; }
#else
using source_signature = int();
int target() { return 1; }
#endif

} // namespace

int main()
{
    psi::functionoid::callable<source_signature, other_traits> const source{ target };
    psi::functionoid::callable<int()> const function{ source };
    return function() == 1 ? 0 : 1;
}
