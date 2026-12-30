// Compiled only, with warnings of GCC as errors (see CMakeLists.txt).
#include <psi/functionoid/functionoid.hpp>

int call_callable( int const a, int const b )
{
    psi::functionoid::callable<int( int )> const function{ [ a, b ]( int const v ) { return a * v + b; } };
    return function( 1 );
}
