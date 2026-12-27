// Compiled twice: as it is, which has to work, and with WRONG_SIGNATURE
// defined, which must not compile (see CMakeLists.txt).

#include <psi/functionoid/functionoid.hpp>

namespace {

#ifdef WRONG_SIGNATURE
int target( float const value ) { return static_cast<int>( value ); }
#else
int target() { return 1; }
#endif

} // namespace

int main()
{
    psi::functionoid::callable<int()> function;
    function = target;
    return function() == 1 ? 0 : 1;
}
