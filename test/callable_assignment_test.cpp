// Assigning a target: what is constructed, moved and destroyed, what may throw,
// and that the replaced target may own the new one or the callable itself.

#include <psi/functionoid/functionoid.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace {

using psi::functionoid::callable;
using psi::functionoid::default_traits;
using psi::functionoid::std_traits;
using psi::functionoid::support_level;

using function_t = callable<int()>;

// Fits the small object buffer, is not trivial and can be assigned.
struct shared_value
{
    std::shared_ptr<int> p_value;
    int operator()() const { return *p_value; }
};

// The same without assignment operators, as a lambda with captures.
struct counted_target
{
    struct counts { int copies{ 0 }; int moves{ 0 }; int live{ 0 }; };

    explicit counted_target( counts & c ) noexcept : p_counts{ &c } { ++p_counts->live; }
    counted_target( counted_target const & other ) noexcept : p_counts{ other.p_counts } { ++p_counts->copies; ++p_counts->live; }
    counted_target( counted_target      && other ) noexcept : p_counts{ other.p_counts } { ++p_counts->moves ; ++p_counts->live; }
    counted_target & operator=( counted_target const & ) = delete;
    ~counted_target() { --p_counts->live; }

    int operator()() const { return p_counts->live; }

    counts * p_counts;
};
static_assert( !function_t::requires_allocation<counted_target> );

struct large_target
{
    std::array<std::byte, 256> padding{};
    int value{ 0 };
    int operator()() const { return value; }
};
static_assert( function_t::requires_allocation<large_target> );

struct throwing_copy_target
{
    throwing_copy_target() = default;
    throwing_copy_target( throwing_copy_target const & ) noexcept( false ) {}
    throwing_copy_target( throwing_copy_target      && ) noexcept {}
    int operator()() const { return 0; }
};

int free_function() { return 42; }

// What cannot throw says so, and only that.
#define EXPECT_NOTHROW_TARGET( expected, function, ... )                               \
    static_assert( std::is_nothrow_constructible_v<function  , __VA_ARGS__> == expected ); \
    static_assert( std::is_nothrow_assignable_v   <function &, __VA_ARGS__> == expected )

EXPECT_NOTHROW_TARGET( true , function_t, shared_value                 );
EXPECT_NOTHROW_TARGET( true , function_t, shared_value         &       );
EXPECT_NOTHROW_TARGET( true , function_t, shared_value         const & );
EXPECT_NOTHROW_TARGET( true , function_t, counted_target               );
EXPECT_NOTHROW_TARGET( true , function_t, throwing_copy_target         );
EXPECT_NOTHROW_TARGET( false, function_t, throwing_copy_target const & );
EXPECT_NOTHROW_TARGET( false, function_t, large_target                 );
EXPECT_NOTHROW_TARGET( false, function_t, large_target         const & );
EXPECT_NOTHROW_TARGET( true , function_t, int (*)()                    );

// The source is a callable: its Traits say whether taking its target can throw.
struct nofail_copy_traits : default_traits { static constexpr auto copyable = support_level::nofail; };
using nofail_copy_function_t = callable<int(), nofail_copy_traits>;

EXPECT_NOTHROW_TARGET( true , function_t            , function_t                     );
EXPECT_NOTHROW_TARGET( false, function_t            , function_t             &       );
EXPECT_NOTHROW_TARGET( false, function_t            , function_t             const & );
EXPECT_NOTHROW_TARGET( true , nofail_copy_function_t, nofail_copy_function_t &       );
EXPECT_NOTHROW_TARGET( true , function_t            , nofail_copy_function_t &       );
EXPECT_NOTHROW_TARGET( true , function_t            , nofail_copy_function_t const & );

// An allocator without memory.
template <typename T>
struct exhausted_allocator
{
    using value_type = T;

    exhausted_allocator() = default;
    template <typename U> exhausted_allocator( exhausted_allocator<U> const & ) noexcept {}

    [[ noreturn ]] T * allocate( std::size_t ) { throw std::bad_alloc{}; }
    void deallocate( T *, std::size_t ) noexcept {}

    template <typename U> bool operator==( exhausted_allocator<U> const & ) const noexcept { return true; }
};
struct exhausted_traits : default_traits { template <typename T> using allocator = exhausted_allocator<T>; };

struct pinned_traits : default_traits
{
    static constexpr auto copyable = support_level::na;
    static constexpr auto moveable = support_level::na;
};

} // namespace

TEST( CallableAssignment, LvalueAndRvalueStruct )
{
    auto const p_value{ std::make_shared<int>( 42 ) };
    shared_value       target      { p_value };
    shared_value const const_target{ p_value };

    function_t function;
    function = target;
    EXPECT_EQ( function()         , 42 );
    EXPECT_EQ( p_value.use_count(), 4 );
    function = const_target;
    EXPECT_EQ( function()         , 42 );
    EXPECT_EQ( p_value.use_count(), 4 );
    function = std::move( target );
    EXPECT_EQ( function()         , 42 );
    EXPECT_EQ( p_value.use_count(), 3 );
    function = nullptr;
    EXPECT_EQ( p_value.use_count(), 2 );
}

TEST( CallableAssignment, LvalueAndRvalueLambda )
{
    auto const p_value{ std::make_shared<int>( 42 ) };
    auto       target      { [ p_value = p_value /*not const*/ ]{ return *p_value; } };
    auto const const_target{ target };

    function_t function;
    function = target;
    EXPECT_EQ( function()         , 42 );
    EXPECT_EQ( p_value.use_count(), 4 );
    function = const_target;
    EXPECT_EQ( function()         , 42 );
    EXPECT_EQ( p_value.use_count(), 4 );
    function = std::move( target );
    EXPECT_EQ( function()         , 42 );
    EXPECT_EQ( p_value.use_count(), 3 );

    function_t const constructed{ const_target };
    EXPECT_EQ( constructed()      , 42 );
    EXPECT_EQ( p_value.use_count(), 4 );
}

TEST( CallableAssignment, NumberOfMoves )
{
    counted_target::counts replaced;
    counted_target::counts assigned;
    {
        function_t function{ counted_target{ replaced } };
        EXPECT_EQ( replaced.moves, 1 );

        function = counted_target{ assigned };
        EXPECT_EQ( replaced.moves , 2 ); // out of the way, to be destroyed last
        EXPECT_EQ( replaced.live  , 0 );
        EXPECT_EQ( assigned.moves , 2 );
        EXPECT_EQ( assigned.copies, 0 );
        EXPECT_EQ( function()     , 1 );
    }
    EXPECT_EQ( replaced.copies, 0 );
    EXPECT_EQ( assigned.live  , 0 );
}

TEST( CallableAssignment, NewTargetOwnedByTheReplacedOne )
{
    auto const p_value{ std::make_shared<int>( 42 ) };
    auto const replace_with_continuation
    {
        []( auto continuation )
        {
            struct node { decltype( continuation ) next; };
            auto   p_node{ std::make_shared<node>( node{ std::move( continuation ) } ) };
            auto & next  { p_node->next };
            function_t function{ [ p_node = std::move( p_node ) ]{ return 0; } };
            function = std::move( next ); // ends the node
            return function();
        }
    };
    EXPECT_EQ( replace_with_continuation( [ p_value ]{ return *p_value; } ), 42 );
    EXPECT_EQ( replace_with_continuation( shared_value{ p_value }         ), 42 );
    EXPECT_EQ( p_value.use_count(), 1 );
}

TEST( CallableAssignment, CallableOwnedByTheReplacedTarget )
{
    struct session
    {
        function_t callback;
        int        id{ 0 };
    };

    auto const p_value{ std::make_shared<int>( 42 ) };
    auto const end_session
    {
        []( auto new_target )
        {
            auto   p_session{ std::make_shared<session>() };
            auto & callback { p_session->callback };
            std::weak_ptr<session> const observer{ p_session };
            callback = [ p_session ]{ return p_session->id; };
            p_session.reset(); // now only its own callback keeps the session alive
            EXPECT_FALSE( observer.expired() );
            callback = std::move( new_target ); // ends the session and the callback
            EXPECT_TRUE ( observer.expired() );
        }
    };
    end_session( [ p_value ]{ return *p_value; } );
    end_session( shared_value{ p_value }         );
    EXPECT_EQ( p_value.use_count(), 1 );
}

TEST( CallableAssignment, DestructorOfTheReplacedTargetSeesTheNewOne )
{
    struct calls_when_destroyed
    {
        calls_when_destroyed( function_t & f, int & r ) noexcept : p_function{ &f }, result{ r } {}
        calls_when_destroyed( calls_when_destroyed const & other ) noexcept : p_function{ nullptr }, result{ other.result } {}
        calls_when_destroyed( calls_when_destroyed      && other ) noexcept : p_function{ std::exchange( other.p_function, nullptr ) }, result{ other.result } {}
        ~calls_when_destroyed() { if ( p_function ) result = (*p_function)(); }

        int operator()() const { return -1; }

        function_t * p_function;
        int        & result;
    };

    auto const p_value{ std::make_shared<int>( 42 ) };
    auto const result_of_replacing_by
    {
        []( auto new_target )
        {
            int        result{ 0 };
            function_t function;
            function = calls_when_destroyed{ function, result };
            function = std::move( new_target );
            return result;
        }
    };
    EXPECT_EQ( result_of_replacing_by( [ p_value ]{ return *p_value; } ), 42 );
    EXPECT_EQ( result_of_replacing_by( shared_value{ p_value }         ), 42 );
}

// Such a callable cannot give its target away, but takes another one.
TEST( CallableAssignment, NeitherCopyableNorMoveable )
{
    auto const p_value{ std::make_shared<int>( 42 ) };
    {
        callable<int(), pinned_traits> function{ shared_value{ p_value } };
        function = [ p_value ]{ return *p_value + 1; };
        EXPECT_EQ( function()         , 43 );
        EXPECT_EQ( p_value.use_count(), 2  );
        function = shared_value{ p_value };
        EXPECT_EQ( function()         , 42 );
        EXPECT_EQ( p_value.use_count(), 2  );
        function = nullptr;
        EXPECT_EQ( p_value.use_count(), 1  );
    }
    EXPECT_EQ( p_value.use_count(), 1 );
}

TEST( CallableAssignment, OwnTarget )
{
    auto const p_value{ std::make_shared<int>( 42 ) };
    callable<int(), std_traits> function{ shared_value{ p_value } };
    function = *function.target<shared_value>();
    EXPECT_EQ( function()         , 42 );
    EXPECT_EQ( p_value.use_count(), 2 );
    function = std::move( *function.target<shared_value>() );
    EXPECT_EQ( function()         , 42 );
    EXPECT_EQ( p_value.use_count(), 2 );
}

TEST( CallableAssignment, FailedAllocationReachesTheCaller )
{
    using exhausted_function_t = callable<int(), exhausted_traits>;

    exhausted_function_t function{ &free_function };
    EXPECT_THROW( function = large_target{}                     , std::bad_alloc );
    EXPECT_EQ   ( function(), 42 );
    EXPECT_THROW( ( exhausted_function_t{ large_target{} } )    , std::bad_alloc );
}
