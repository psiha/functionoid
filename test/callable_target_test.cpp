// The kinds of targets a callable takes, and asking it which one it holds.

#include <psi/functionoid/functionoid.hpp>

#include <gtest/gtest.h>

#include <concepts>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace {

using psi::functionoid::callable;
using psi::functionoid::std_traits; // with RTTI, for target() and contains()

int forty_two() { return 42; }

struct seventeen
{
    int operator()() const { return 17; }
    friend bool operator==( seventeen, seventeen ) { return true; }
};

struct return_int
{
    int value;
    int operator()() const { return value; }
    friend bool operator==( return_int, return_int ) = default;
};

struct number
{
    explicit number( int const v ) : value{ v } {}

    int  negated (         ) const { return -value; }
    int  plus    ( int add ) const { return value + add; }
    void set     ( int set )       { value = set; }
    virtual int doubled() const { return value * 2; }
    virtual ~number() = default;

    int value;
};

// Callables cannot be compared with each other.
template <typename Callable>
concept comparable = requires( Callable const & callable ) { { callable == callable } -> std::convertible_to<bool>; };
template <typename Callable>
concept unequal_comparable = requires( Callable const & callable ) { { callable != callable } -> std::convertible_to<bool>; };

static_assert( !comparable        <callable<int()>            > );
static_assert( !unequal_comparable<callable<int()>            > );
static_assert( !comparable        <callable<int(), std_traits>> );
static_assert( !unequal_comparable<callable<int(), std_traits>> );
static_assert(  comparable        <return_int                 > ); // the concepts do find a comparison
static_assert(  unequal_comparable<return_int                 > );

} // namespace

namespace user {

struct compared_by_function_equal
{
    int value;
    int operator()() const { return value; }
};

// A type without operator== takes part in contains() through this overload.
bool function_equal( compared_by_function_equal const & left, compared_by_function_equal const & right ) { return left.value == right.value; }

} // namespace user

TEST( CallableTarget, MemberFunctionPointer )
{
    number x{ 5 };

    callable<int( number const & )> by_reference{ &number::negated };
    EXPECT_EQ( by_reference( x ), -5 );
    by_reference = &number::doubled; // virtual
    EXPECT_EQ( by_reference( x ), 10 );

    callable<int( number *, int )> by_pointer;
    by_pointer = &number::plus;
    EXPECT_EQ( by_pointer( &x, 3 ), 8 );

    callable<int( std::shared_ptr<number const>, int )> const by_smart_pointer{ &number::plus };
    EXPECT_EQ( by_smart_pointer( std::make_shared<number const>( 1 ), 3 ), 4 );

    callable<void( number &, int )> const non_const{ &number::set };
    non_const( x, 7 );
    EXPECT_EQ( x.value, 7 );
}

TEST( CallableTarget, MemberFunctionPointerVariable )
{
    auto       pointer      { &number::negated };
    auto const const_pointer{ &number::negated };
    callable<int( number const & )> function{ pointer };
    EXPECT_EQ( function( number{ 1 } ), -1 );
    function = const_pointer;
    EXPECT_EQ( function( number{ 2 } ), -2 );
    function = pointer;
    EXPECT_EQ( function( number{ 3 } ), -3 );
}

TEST( CallableTarget, DataMemberPointer )
{
    callable<int( number const & )> const function{ &number::value };
    EXPECT_EQ( function( number{ 5 } ), 5 );
}

TEST( CallableTarget, NullPointersAreEmptyTargets )
{
    int (number::* const null_member  )() const { nullptr };
    int (        * const null_function)()       { nullptr };

    callable<int( number const & )> member{ null_member };
    EXPECT_TRUE ( member.empty() );
    member = &number::negated;
    EXPECT_FALSE( member.empty() );
    member = null_member;
    EXPECT_TRUE ( member.empty() );

    callable<int()> function{ null_function };
    EXPECT_TRUE( function.empty() );
}

TEST( CallableTarget, FunctionOfAnotherSignature )
{
    callable<long()> function{ forty_two };
    EXPECT_EQ( function(), 42 );
    function = seventeen{};
    function = forty_two;
    EXPECT_EQ( function(), 42 );
}

TEST( CallableTarget, TargetOfTheRequestedType )
{
    callable<int(), std_traits> function;

    function = &forty_two;
    ASSERT_TRUE ( function.target<int (*)()>() );
    EXPECT_EQ   ( *function.target<int (*)()>(), &forty_two );
    EXPECT_FALSE( function.target<seventeen>() );

    function = seventeen{};
    EXPECT_FALSE( function.target<int (*)()>() );
    EXPECT_TRUE ( function.target<seventeen>() );

    callable<int( number const & ), std_traits> const member{ &number::negated };
    ASSERT_TRUE( member.target<int (number::*)() const>() );
    EXPECT_EQ  ( *member.target<int (number::*)() const>(), &number::negated );
}

// The target of a reference wrapper is the object it refers to.
TEST( CallableTarget, ReferenceWrappers )
{
    seventeen       object;
    seventeen const const_object;

    callable<int(), std_traits> function;

    function = std::ref( object );
    EXPECT_EQ( function(), 17 );
    EXPECT_EQ( function.target<seventeen>(), &object );
    function = seventeen{};
    auto const reference{ std::ref( object ) };
    function = reference; // an lvalue
    EXPECT_EQ( function(), 17 );
    EXPECT_EQ( function.target<seventeen>(), &object );

    function = std::cref( const_object );
    EXPECT_EQ   ( function(), 17 );
    EXPECT_EQ   ( function.target<seventeen const         >(), &const_object );
    EXPECT_EQ   ( function.target<seventeen const volatile>(), &const_object );
    EXPECT_FALSE( function.target<seventeen               >() );
    EXPECT_FALSE( function.target<seventeen       volatile>() );
}

TEST( CallableTarget, Contains )
{
    auto             const function_pointer{ &forty_two };
    seventeen        const object          {};
    return_int       const zero            { 0  };
    return_int       const twelve          { 12 };

    callable<int(), std_traits> function;
    EXPECT_FALSE( function.contains( function_pointer ) );

    function = &forty_two;
    EXPECT_TRUE ( function.contains( function_pointer ) );
    EXPECT_FALSE( function.contains( object           ) );
    EXPECT_FALSE( function.contains( twelve           ) );

    function = seventeen{};
    EXPECT_FALSE( function.contains( function_pointer ) );
    EXPECT_TRUE ( function.contains( object           ) );
    EXPECT_FALSE( function.contains( twelve           ) );

    function = return_int{ 12 };
    EXPECT_FALSE( function.contains( function_pointer ) );
    EXPECT_FALSE( function.contains( object           ) );
    EXPECT_FALSE( function.contains( zero             ) );
    EXPECT_TRUE ( function.contains( twelve           ) );

    user::compared_by_function_equal const one{ 1 };
    user::compared_by_function_equal const two{ 2 };
    function = user::compared_by_function_equal{ 1 };
    EXPECT_TRUE ( function.contains( one ) );
    EXPECT_FALSE( function.contains( two ) );
}

TEST( CallableTarget, MoveOnlyArgumentsAndResult )
{
    using pointer = std::unique_ptr<int>;
    callable<pointer( pointer, pointer && )> const sum{ []( pointer const left, pointer && right ) { return std::make_unique<int>( *left + *right ); } };
    EXPECT_EQ( *sum( std::make_unique<int>( 1 ), std::make_unique<int>( 2 ) ), 3 );
}
