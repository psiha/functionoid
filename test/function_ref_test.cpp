#include <psi/functionoid/function_ref.hpp>

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <stdexcept>
#include <type_traits>

namespace {

int g_value{ 0 };

// Stands in for a C API: it takes a noexcept function and a word to pass to it.
[[ gnu::noinline ]] int c_api( int (* const callback)( void *, int ) noexcept, void * const data, int const argument ) noexcept
{
    return callback( data, argument );
}

// The wrapper is a variable of the caller: it lives as long as the C API needs
// it and keeps the exception until check_failure().
template <typename F>
int call_through_c_api( F && callable, int const argument )
{
    using Ref = psi::functionoid::function_ref<int( int ) noexcept>;

    auto       wrapper { Ref::make_exception_tunneling_callable( std::forward<F>( callable ) ) };
    auto const callback{ Ref::make_c_callback( wrapper ) };
    auto const result  { c_api( callback.second, callback.first, argument ) };
    wrapper.check_failure();
    return result;
}

void throw_if_negative( int const value ) { if ( value < 0 ) throw std::runtime_error{ "negative" }; }

int function_that_throws( int const value ) { throw_if_negative( value ); return value; }

template <typename Ref, typename F>
concept makes_c_callback = requires( F && callable ) { Ref::make_c_callback( std::forward<F>( callable ) ); };

// What make_c_callback() refuses: a callable that may throw, for a noexcept
// signature. The pair would point to a wrapper that is gone on return.
namespace refusal {

using NoexceptRef = psi::functionoid::function_ref<int( int ) noexcept>;
using MayThrowRef = psi::functionoid::function_ref<int( int )>;

struct Small       { int operator()( int v ) const { return v; } };
struct Large       { void * data[ 8 ]{}; int operator()( int v ) const { return v; } };
struct NoexceptLarge { void * data[ 8 ]{}; int operator()( int v ) const noexcept { return v; } };
using Captureless = decltype( []( int v ) { return v; } );
using NoexceptCaptureless = decltype( []( int v ) noexcept { return v; } );
using Wrapper = decltype( NoexceptRef::make_exception_tunneling_callable( std::declval<Large &>() ) );

static_assert( !makes_c_callback<NoexceptRef, Small         > );
static_assert( !makes_c_callback<NoexceptRef, Small       & > );
static_assert( !makes_c_callback<NoexceptRef, Small const & > );
static_assert( !makes_c_callback<NoexceptRef, Large         > );
static_assert( !makes_c_callback<NoexceptRef, Large       & > );
static_assert( !makes_c_callback<NoexceptRef, Captureless   > );
static_assert( !makes_c_callback<NoexceptRef, Captureless & > );
static_assert( !makes_c_callback<NoexceptRef, int (*&)( int )> );

// the same callables, for a signature that may throw
static_assert( makes_c_callback<MayThrowRef, Small         > );
static_assert( makes_c_callback<MayThrowRef, Large       & > );
static_assert( makes_c_callback<MayThrowRef, Captureless   > );

// callables that do not throw: stored in the word, or borrowed
static_assert( makes_c_callback<NoexceptRef, NoexceptCaptureless   > );
static_assert( makes_c_callback<NoexceptRef, NoexceptCaptureless & > );
static_assert( makes_c_callback<NoexceptRef, NoexceptLarge       & > );
static_assert( makes_c_callback<NoexceptRef, NoexceptLarge         > );
static_assert( makes_c_callback<NoexceptRef, int (*)( int ) noexcept > );
static_assert( makes_c_callback<NoexceptRef, Wrapper & > );
static_assert( makes_c_callback<NoexceptRef, Wrapper const & > );

// a temporary wrapper: only a constructor takes it, for a call in the same expression
static_assert( !makes_c_callback<NoexceptRef, Wrapper> );
static_assert( std::is_constructible_v<NoexceptRef, Wrapper> );

} // namespace refusal

// Which function_ref gives its target to another one.
namespace copies {

using NoexceptRef = psi::functionoid::function_ref<int( int ) noexcept>;
using MayThrowRef = psi::functionoid::function_ref<int( int )>;
using OtherRef    = psi::functionoid::function_ref<long( int )>;

// a copy or a move, whatever the source is, is the trivial one
template <typename Ref>
bool constexpr copies_trivially
{
    std::is_trivially_constructible_v<Ref, Ref       & > &&
    std::is_trivially_constructible_v<Ref, Ref const & > &&
    std::is_trivially_constructible_v<Ref, Ref         > &&
    std::is_trivially_constructible_v<Ref, Ref const   >
};
static_assert( copies_trivially<NoexceptRef> );
static_assert( copies_trivially<MayThrowRef> );

// noexcept may be dropped but not added
static_assert( std::is_nothrow_constructible_v<MayThrowRef, NoexceptRef       & > );
static_assert( std::is_nothrow_constructible_v<MayThrowRef, NoexceptRef const & > );
static_assert( std::is_nothrow_constructible_v<MayThrowRef, NoexceptRef         > );
static_assert( !std::is_constructible_v<NoexceptRef, MayThrowRef & > );
static_assert( !std::is_constructible_v<NoexceptRef, MayThrowRef   > );
static_assert( !MayThrowRef{ NoexceptRef{} } );
static_assert( MayThrowRef::make_c_callback( MayThrowRef{} ).first  == nullptr );
static_assert( MayThrowRef::make_c_callback( NoexceptRef{} ).second == nullptr );
static_assert( NoexceptRef::make_c_callback( NoexceptRef{} ).second == nullptr );
static_assert( !makes_c_callback<NoexceptRef, MayThrowRef & > );

// another signature: the ref is borrowed like any other large callable
static_assert( std::is_constructible_v<OtherRef, MayThrowRef & > );
static_assert( !MayThrowRef::takes_target_of<OtherRef> );
static_assert( !OtherRef   ::takes_target_of<MayThrowRef> );

// a type that cannot be called is refused without a compile error
static_assert( !std::is_constructible_v<MayThrowRef, int> );
static_assert( !std::is_constructible_v<NoexceptRef, int> );

} // namespace copies

// Twice and three times the argument: two targets to tell apart, one stored in
// the data word and one borrowed.
struct Multiply
{
    int factor;
    int operator()( int const v ) const noexcept { return v * factor; }
};
struct LargeMultiply
{
    int factor;
    void * unused[ 2 ]{};
    int operator()( int const v ) const noexcept { return v * factor; }
};

// Keeps a ref that it got by value, the way a class stores a callback.
template <typename Ref>
struct Keeper
{
    Ref member;
    explicit Keeper( Ref parameter ) noexcept : member{ parameter } {}
};

// The ref in the result outlives the parameter it is made from.
template <typename Ref, typename Source>
[[ gnu::noinline ]] Keeper<Ref> keep( Source parameter ) noexcept { return Keeper<Ref>{ parameter }; }

[[ gnu::noinline ]] int call_c_pair( std::pair<void *, int (*)( void *, int )> const pair, int const v ) { return pair.second( pair.first, v ); }

} // namespace

// A copy refers to the target of its source, not to the source.
TEST( FunctionRefTest, CopyTakesOverTheTarget )
{
    using Ref = psi::functionoid::function_ref<int( int )>;

    LargeMultiply const twice{ 2 };
    LargeMultiply const thrice{ 3 };
    static_assert( !Ref::stored_inline<LargeMultiply> );

    Ref source{ twice };

    Ref braced         { source };
    Ref fromConstRvalue{ static_cast<Ref const &&>( source ) };
    Ref moved          { std::move( source ) };

    Ref copyInitialized = source;

    Ref assigned;
    assigned = source;

    source = Ref{ thrice };

    EXPECT_EQ( braced         ( 5 ), 10 );
    EXPECT_EQ( copyInitialized( 5 ), 10 );
    EXPECT_EQ( fromConstRvalue( 5 ), 10 );
    EXPECT_EQ( moved          ( 5 ), 10 );
    EXPECT_EQ( assigned       ( 5 ), 10 );
    EXPECT_EQ( source         ( 5 ), 15 );
}

TEST( FunctionRefTest, KeptParameterOutlivesIt )
{
    using Ref = psi::functionoid::function_ref<int( int )>;

    LargeMultiply const large{ 2 };

    auto const borrowing{ keep<Ref>( Ref{ large         } ) };
    auto const owning   { keep<Ref>( Ref{ Multiply{ 3 } } ) };

    EXPECT_EQ( borrowing.member( 5 ), 10 );
    EXPECT_EQ( owning   .member( 5 ), 15 );

    // Copying a Keeper that is not const also considers its constructor from a ref.
    auto       keeper{ borrowing };
    auto const copy  { keeper };
    keeper = owning;
    EXPECT_EQ( copy  .member( 5 ), 10 );
    EXPECT_EQ( keeper.member( 5 ), 15 );
}

TEST( FunctionRefTest, DroppingNoexceptTakesOverTheTarget )
{
    using Ref         = psi::functionoid::function_ref<int( int )>;
    using NoexceptRef = psi::functionoid::function_ref<int( int ) noexcept>;

    LargeMultiply const large{ 2 };

    NoexceptRef source   { large  };
    Ref         converted{ source };
    auto const  kept     { keep<Ref>( NoexceptRef{ Multiply{ 3 } } ) };

    source = NoexceptRef{ Multiply{ 4 } };

    EXPECT_EQ( converted  ( 5 ), 10 );
    EXPECT_EQ( kept.member( 5 ), 15 );
}

// A class derived from a function_ref converts to it like to any other base.
TEST( FunctionRefTest, DerivedRefGivesItsTarget )
{
    using Ref         = psi::functionoid::function_ref<int( int )>;
    using NoexceptRef = psi::functionoid::function_ref<int( int ) noexcept>;
    struct Derived         : Ref         { using Ref        ::Ref;         };
    struct NoexceptDerived : NoexceptRef { using NoexceptRef::NoexceptRef; };

    LargeMultiply const large{ 2 };

    auto const kept        { keep<Ref>( Derived        { large } ) };
    auto const keptNoexcept{ keep<Ref>( NoexceptDerived{ large } ) };

    Derived    source{ large };
    auto const pair  { Ref::make_c_callback( source ) };
    source = Derived{ Multiply{ 3 } };

    EXPECT_EQ( kept        .member( 5 ), 10 );
    EXPECT_EQ( keptNoexcept.member( 5 ), 10 );
    EXPECT_EQ( call_c_pair( pair   , 5 ), 10 );
}

TEST( FunctionRefTest, CCallbackOfARefRefersToItsTarget )
{
    using Ref         = psi::functionoid::function_ref<int( int )>;
    using NoexceptRef = psi::functionoid::function_ref<int( int ) noexcept>;

    LargeMultiply const large{ 2 };

    Ref         source        { large };
    NoexceptRef noexceptSource{ large };

    auto const pair        { Ref::make_c_callback( source         ) };
    auto const fromNoexcept{ Ref::make_c_callback( noexceptSource ) };

    source         = Ref        { Multiply{ 3 } };
    noexceptSource = NoexceptRef{ Multiply{ 3 } };

    EXPECT_EQ( call_c_pair( pair        , 5 ), 10 );
    EXPECT_EQ( call_c_pair( fromNoexcept, 5 ), 10 );
}

// A ref of another signature is borrowed: it calls what that one holds.
TEST( FunctionRefTest, RefOfAnotherSignatureIsBorrowed )
{
    using Ref      = psi::functionoid::function_ref<int( int )>;
    using OtherRef = psi::functionoid::function_ref<long( int )>;

    LargeMultiply const large{ 2 };

    Ref      source{ large  };
    OtherRef other { source };

    source = Ref{ Multiply{ 3 } };

    EXPECT_EQ( other( 5 ), 15 );
}

// The wrapper stores a small lvalue by value: for a ref, a copy of the ref.
TEST( FunctionRefTest, TunnelingWrapperHoldsACopyOfTheRef )
{
    using Ref = psi::functionoid::function_ref<int( int )>;

    LargeMultiply const large{ 2 };
    Ref source{ large };

    auto const wrapper{ Ref::make_exception_tunneling_callable( source ) };

    source = Ref{ Multiply{ 3 } };

    EXPECT_EQ( wrapper( 5 ), 10 );
}

TEST( FunctionRefTest, InvokesBoundLambda )
{
    psi::functionoid::function_ref<void()> ref{ [] { g_value = 42; } };
    ASSERT_TRUE( ref );
    ref();
    EXPECT_EQ( g_value, 42 );
}

TEST( FunctionRefTest, NoexceptIntReturn )
{
    psi::functionoid::function_ref<int() noexcept> ref{ []() noexcept -> int { return 7; } };
    EXPECT_EQ( ref(), 7 );
}

TEST( FunctionRefTest, EmptyIsFalse )
{
    psi::functionoid::function_ref<void()> ref;
    EXPECT_FALSE( ref );
}

TEST( FunctionRefTest, BoostAliasMatchesPsi )
{
    psi::functionoid::function_ref<void()> ref{ [] { ++g_value; } };
    ref();
    EXPECT_EQ( g_value, 43 );
}

// A callable small and trivial enough to live in the ref's data word is copied
// into it, not pointed at, so it does not outlive-borrow anything: a ref built
// from a temporary stays valid after the full-expression, and may be returned.
TEST( FunctionRefTest, InlineStoredCallableSurvivesItsTemporary )
{
    int value{ 0 };
    auto const makeRef{ [ &value ]{
        // the lambda is a temporary of this full-expression; it captures one
        // pointer, so the ref takes a copy rather than its address
        return psi::functionoid::function_ref<void( int )>{
            [ p = &value ]( int const v ) { *p = v; }
        };
    } };
    auto const ref{ makeRef() };
    ref( 11 );
    EXPECT_EQ( value, 11 );
}

TEST( FunctionRefTest, InlineStorageClassification )
{
    using Ref = psi::functionoid::function_ref<void( int )>;

    int a{}, b{};
    auto const capturesOnePointer { [ pA = &a ]            ( int const v ) { *pA = v; } };
    auto const capturesTwoPointers{ [ pA = &a, pB = &b ]( int const v ) { *pA = *pB = v; } };

    // copied into the data word -> the ref borrows nothing
    static_assert( Ref::stored_inline<decltype( capturesOnePointer  )> );
    // too large -> the ref points at the caller's object, which must outlive it
    static_assert( !Ref::stored_inline<decltype( capturesTwoPointers )> );
    // a plain function pointer is copied too
    static_assert( Ref::stored_inline<void (*)( int )> );

    EXPECT_TRUE( Ref{ capturesTwoPointers } ); // the borrowing overload still works for an lvalue
}

// The compiler does not see here which callable it gets, as in most uses.
[[ gnu::noinline ]] static int call_with_5( psi::functionoid::function_ref<int( int )> const function ) { return function( 5 ); }

// What a callable that is stored inline has captured arrives in the call whole,
// for every size and type of the captures and for const and other callables.
TEST( FunctionRefTest, InlineStoredCapturesReadBack )
{
    using Ref = psi::functionoid::function_ref<int( int )>;

    struct Overloaded
    {
        int offset;
        int operator()( int const v )       { return v + offset; }
        int operator()( int const v ) const { return v - offset; }
    };
    struct WithOwnAssignment // copied trivially, although it is not a trivially copyable type
    {
        int offset;
        explicit WithOwnAssignment( int const o ) : offset{ o } {}
        WithOwnAssignment( WithOwnAssignment const & ) = default;
        WithOwnAssignment & operator=( WithOwnAssignment const & other ) { offset = other.offset; return *this; }
        int operator()( int const v ) const { return v + offset; }
    };

    for ( int i{ 1 }; i < 4; ++i )
    {
        int         referred{ i };
        char  const small   { static_cast<char >( i ) };
        float const real    { static_cast<float>( i ) };

        auto const byByte      { [ small                     ]( int const v ) { return v * small;                                                 } };
        auto const byThreeBytes{ [ small, a = '\2', b = '\3' ]( int const v ) { return small * v + 10 * a + b;                                    } };
        auto const byTwoInts   { [ i, j = i * 10             ]( int const v ) { return i * v + j;                                                 } };
        auto const byTwoFloats { [ real, half = .5f          ]( int const v ) { return static_cast<int>( real * static_cast<float>( v ) + half ); } };
        auto const byReference { [ &referred                 ]( int const v ) { return referred += v;                                             } };

        Overloaded       modifiable{ i };
        Overloaded const constant  { i };

        static_assert( Ref::stored_inline<decltype( byThreeBytes )> );
        static_assert( Ref::stored_inline<decltype( byTwoInts    )> );
        static_assert( Ref::stored_inline<decltype( byTwoFloats  )> );
        static_assert( Ref::stored_inline<WithOwnAssignment> && !std::is_trivially_copyable_v<WithOwnAssignment> );

        EXPECT_EQ( call_with_5( byByte                 ),  5 * i );
        EXPECT_EQ( call_with_5( byThreeBytes           ),  5 * i + 23 );
        EXPECT_EQ( call_with_5( byTwoInts              ), 15 * i );
        EXPECT_EQ( call_with_5( byTwoFloats            ),  5 * i );
        EXPECT_EQ( call_with_5( byReference            ),  5 + i );
        EXPECT_EQ( referred                             ,  5 + i );
        EXPECT_EQ( call_with_5( modifiable             ),  5 + i );
        EXPECT_EQ( call_with_5( constant               ),  5 - i );
        EXPECT_EQ( call_with_5( WithOwnAssignment{ i } ),  5 + i );
    }
}

// The callables a tunneling wrapper takes: it owns some and refers to others.
TEST( FunctionRefTest, ThrowingCallableThroughCApi )
{
    int offset{ 100 };

    auto       small     { [ &offset ]( int const v ) { throw_if_negative( v ); return v + offset; } };
    auto const constSmall{ small };
    auto       large     { [ &offset, calls = std::array<int, 16>{} ]( int const v ) mutable
                           { throw_if_negative( v ); return v + offset + ++calls[ 0 ]; } };
    struct MoveOnly
    {
        std::unique_ptr<int> offset;
        int operator()( int const v ) { throw_if_negative( v ); return v + *offset; }
    } moveOnly{ std::make_unique<int>( 100 ) };

    EXPECT_EQ   ( call_through_c_api( small     ,  1 ), 101 );
    EXPECT_THROW( call_through_c_api( small     , -1 ), std::runtime_error );
    EXPECT_EQ   ( call_through_c_api( constSmall,  2 ), 102 );
    EXPECT_THROW( call_through_c_api( constSmall, -1 ), std::runtime_error );
    // the wrapper refers to these two, so their state is the caller's
    EXPECT_EQ   ( call_through_c_api( large     ,  1 ), 102 );
    EXPECT_EQ   ( call_through_c_api( large     ,  1 ), 103 );
    EXPECT_THROW( call_through_c_api( large     , -1 ), std::runtime_error );
    EXPECT_EQ   ( call_through_c_api( moveOnly  ,  3 ), 103 );
    EXPECT_THROW( call_through_c_api( moveOnly  , -1 ), std::runtime_error );

    // a function, kept as a pointer
    EXPECT_EQ   ( call_through_c_api( function_that_throws,  5 ), 5 );
    EXPECT_THROW( call_through_c_api( function_that_throws, -1 ), std::runtime_error );

    // temporaries, which the wrapper owns
    EXPECT_EQ   ( call_through_c_api( []( int const v ) { throw_if_negative( v ); return v; }, 4 ), 4 );
    EXPECT_EQ   ( call_through_c_api( MoveOnly{ std::make_unique<int>( 10 ) }, 4 ), 14 );
    EXPECT_THROW( call_through_c_api( MoveOnly{ std::make_unique<int>( 10 ) }, -4 ), std::runtime_error );
}

// The wrapper returns what the signature says, not what the callable returns.
TEST( FunctionRefTest, TunnelingWrapperConvertsTheResult )
{
    using VoidRef = psi::functionoid::function_ref<void( int ) noexcept>;
    using IntRef  = psi::functionoid::function_ref<int ( int ) noexcept>;

    int  calls{ 0 };
    auto callable{ [ &calls ]( int const v ) -> long { throw_if_negative( v ); return v + ++calls; } };

    auto       discarding{ VoidRef::make_exception_tunneling_callable( callable ) };
    auto const callback  { VoidRef::make_c_callback( discarding ) };
    static_assert( std::is_void_v<decltype( discarding( 1 ) )> );
    callback.second( callback.first, 1 );
    EXPECT_EQ      ( calls, 1 );
    EXPECT_NO_THROW( discarding.check_failure() );
    callback.second( callback.first, -1 );
    EXPECT_THROW   ( discarding.check_failure(), std::runtime_error );

    auto converting{ IntRef::make_exception_tunneling_callable( callable ) };
    static_assert( std::is_same_v<decltype( converting( 1 ) ), int> );
    EXPECT_EQ   ( converting(  1 ), 3 );
    EXPECT_EQ   ( converting( -1 ), 0 );
    EXPECT_THROW( converting.check_failure(), std::runtime_error );
}

// A callable that does not throw goes to make_c_callback() as it is.
TEST( FunctionRefTest, NoexceptCallableThroughCApi )
{
    using Ref = psi::functionoid::function_ref<int( int ) noexcept>;

    // without captures: nothing is borrowed, so a temporary will do
    auto const byValue{ Ref::make_c_callback( []( int const v ) noexcept { return v + 1; } ) };
    EXPECT_EQ( c_api( byValue.second, byValue.first, 1 ), 2 );

    // an lvalue that outlives the callback
    int        calls   { 0 };
    auto       large   { [ &calls, offsets = std::array<int, 16>{ 100 } ]( int const v ) noexcept { ++calls; return v + offsets[ 0 ]; } };
    auto const borrowed{ Ref::make_c_callback( large ) };
    EXPECT_EQ( c_api( borrowed.second, borrowed.first, 1 ), 101 );
    EXPECT_EQ( calls, 1 );
}
