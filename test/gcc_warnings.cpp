// Compiled only, with warnings of GCC as errors (see CMakeLists.txt).
#include <psi/functionoid/function_ref.hpp>
#include <psi/functionoid/functionoid.hpp>

int call_callable( int const a, int const b )
{
    psi::functionoid::callable<int( int )> const function{ [ a, b ]( int const v ) { return a * v + b; } };
    return function( 1 );
}

using ref = psi::functionoid::function_ref<int( int )>;

int call_ref( ref );

int call_without_captures(                           ) { return call_ref( []      ( int const v ) { return v;         } ); }
int call_with_pointer    ( int  const * p            ) { return call_ref( [ p    ]( int const v ) { return *p * v;    } ); }
int call_with_byte       ( char const a              ) { return call_ref( [ a    ]( int const v ) { return a * v;     } ); }
int call_with_two_values ( int  const a, int const b ) { return call_ref( [ a, b ]( int const v ) { return a * v + b; } ); }
int call_with_padding    ( char const a, int const b ) { return call_ref( [ a, b ]( int const v ) { return a * v + b; } ); }
int call_function        ( int ( * f )( int )        ) { return call_ref( f ); }
