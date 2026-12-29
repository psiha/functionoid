// Assigning a target: what is constructed, moved and destroyed, what may throw,
// and that the replaced target may own the new one or the callable itself.

#include <psi/functionoid/functionoid.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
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

struct copy_only_traits : default_traits { static constexpr auto moveable = support_level::na; };
using copy_only_function_t = callable<int(), copy_only_traits>;

struct trivially_copied_traits : default_traits
{
    static constexpr auto copyable = support_level::trivial;
    static constexpr auto moveable = support_level::trivial;
};

// These replace their target without a call to destroy it.
struct plain_copy_traits : nofail_copy_traits { static constexpr auto destructor = support_level::trivial; };
struct plain_move_traits : plain_copy_traits  { static constexpr auto copyable   = support_level::na     ; };

template <typename Traits>
struct self_assignable : Traits { static constexpr bool self_assignment = true; };

// Callables with these fit the buffer of those with default_traits.
struct compact_traits : default_traits
{
    static constexpr std::uint8_t sbo_size      = 3 * sizeof ( void * );
    static constexpr std::uint8_t sbo_alignment =     alignof( void * );
};

// Holds an object owned by shared pointers. When the last of them goes, the
// object is destroyed and its memory is filled with a pattern instead of being
// freed, so that a later write to it shows without a sanitizer.
template <typename T>
class watched_storage
{
public:
    template <typename ... Args>
    std::shared_ptr<T> make( Args && ... args )
    {
        return
        {
            ::new ( static_cast<void *>( bytes_.data() ) ) T{ std::forward<Args>( args )... },
            [ this ]( T * const p_object )
            {
                p_object->~T();
                bytes_.fill( pattern );
            }
        };
    }

    bool untouched_since_the_end() const
    {
        return std::ranges::all_of( bytes_, []( std::byte const value ){ return value == pattern; } );
    }

private:
    static constexpr std::byte pattern{ 0xA5 };

    alignas( T ) std::array<std::byte, sizeof( T )> bytes_{};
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

TEST( CallableAssignment, SourceCallableOwnedByTheReplacedTarget )
{
    auto const p_value{ std::make_shared<int>( 42 ) };
    auto const replace_with_continuation
    {
        [ & ]<typename Function>( std::type_identity<Function>, auto const assign )
        {
            struct node { Function next; };
            watched_storage<node> storage;
            auto     p_node{ storage.make( shared_value{ p_value } ) };
            auto   & next  { p_node->next };
            Function function{ [ p_node = std::move( p_node ) ]{ return 0; } };
            assign( function, next ); // ends the node
            EXPECT_TRUE( storage.untouched_since_the_end() );
            EXPECT_EQ  ( function()         , 42 );
            EXPECT_EQ  ( p_value.use_count(), 2  );
        }
    };
    auto const copy{ []( auto & function, auto & next ){ function =            next  ; } };
    auto const move{ []( auto & function, auto & next ){ function = std::move( next ); } };
    replace_with_continuation( std::type_identity<function_t          >{}, copy );
    replace_with_continuation( std::type_identity<function_t          >{}, move );
    replace_with_continuation( std::type_identity<copy_only_function_t>{}, copy );
    EXPECT_EQ( p_value.use_count(), 1 );
}

// Moving the replaced target out of the way moves such a source, too.
TEST( CallableAssignment, SourceCallableStoredInTheReplacedTarget )
{
    using address_function_t = callable<void const *()                >;
    using compact_function_t = callable<void const *(), compact_traits>;

    struct holder
    {
        compact_function_t next;
        void const * operator()() const { return &next; }
    };

    auto const p_value{ std::make_shared<int>( 42 ) };
    address_function_t function{ holder{ [ p_value ]() -> void const * { return p_value.get(); } } };
    function = *static_cast<compact_function_t const *>( function() );
    EXPECT_EQ( function()         , p_value.get() );
    EXPECT_EQ( p_value.use_count(), 2 );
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
    end_session( function_t{ shared_value{ p_value } }             );
    end_session( nofail_copy_function_t{ shared_value{ p_value } } );
    end_session( nullptr                         );
    EXPECT_EQ( p_value.use_count(), 1 );
}

TEST( CallableAssignment, NothingIsWrittenAfterTheReplacedTargetIsDestroyed )
{
    struct session
    {
        function_t callback;
        int        id{ 0 };
    };

    auto const p_value{ std::make_shared<int>( 42 ) };
    auto const end_session
    {
        []( auto const replace )
        {
            watched_storage<session> storage;
            auto   p_session{ storage.make() };
            auto & callback { p_session->callback };
            callback = [ p_session ]{ return p_session->id; };
            p_session.reset(); // now only its own callback keeps the session alive
            EXPECT_FALSE( storage.untouched_since_the_end() );
            replace( callback ); // ends the session and the callback
            EXPECT_TRUE ( storage.untouched_since_the_end() );
        }
    };
    function_t             const same_traits { shared_value{ p_value } };
    nofail_copy_function_t const other_traits{ shared_value{ p_value } };
    end_session( [  ]( function_t & callback ){ callback = nullptr;                                 } );
    end_session( [  ]( function_t & callback ){ callback.assign( nullptr );                         } );
    end_session( [  ]( function_t & callback ){ callback.clear();                                   } );
    end_session( [  ]( function_t & callback ){ callback = static_cast<int (*)()>( nullptr );       } );
    end_session( [  ]( function_t & callback ){ callback = function_t{};                            } );
    end_session( [ &]( function_t & callback ){ callback = same_traits;                             } );
    end_session( [ &]( function_t & callback ){ callback = function_t{ shared_value{ p_value } };   } );
    end_session( [ &]( function_t & callback ){ callback = other_traits;                            } );
    end_session( [ &]( function_t & callback ){ callback = shared_value{ p_value };                 } );
    EXPECT_EQ( p_value.use_count(), 3 );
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
    EXPECT_EQ( result_of_replacing_by( function_t{ shared_value{ p_value } }             ), 42 );
    EXPECT_EQ( result_of_replacing_by( nofail_copy_function_t{ shared_value{ p_value } } ), 42 );
}

TEST( CallableAssignment, DestructorOfTheClearedTargetSeesAnEmptyCallable )
{
    bool was_empty{ false };
    function_t function;
    auto const observe{ [ & ]( int * ){ was_empty = function.empty(); } };
    int  value{ 0 };

    function = [ p_value = std::shared_ptr<int>{ &value, observe } ]{ return *p_value; };
    function = nullptr;
    EXPECT_TRUE( was_empty );

    was_empty = false;
    function = [ p_value = std::shared_ptr<int>{ &value, observe } ]{ return *p_value; };
    function.clear();
    EXPECT_TRUE( was_empty );
}

// A copy takes the place of the move and the source loses its target.
TEST( CallableAssignment, CopyableButNotMoveable )
{
    auto const p_value{ std::make_shared<int>( 42 ) };
    copy_only_function_t source{ shared_value{ p_value } };
    copy_only_function_t function{ std::move( source ) };
    EXPECT_TRUE( source.empty() );
    EXPECT_EQ  ( function()         , 42 );
    EXPECT_EQ  ( p_value.use_count(), 2  );
    source = function;
    EXPECT_EQ  ( source()           , 42 );
    EXPECT_EQ  ( p_value.use_count(), 3  );
    source  .clear();
    function.clear();
    EXPECT_EQ  ( p_value.use_count(), 1  );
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
        function = callable<int(), trivially_copied_traits>{ &free_function };
        EXPECT_EQ( function()         , 42 );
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

// A callable whose Traits allow it to be assigned to itself stays as it is, in whatever way that is done.
TEST( CallableAssignment, Itself )
{
    auto const assign_to_itself
    {
        []( auto & function, auto const check )
        {
            auto & same{ function }; // hides the self assignment from compiler warnings
            if constexpr ( std::is_copy_assignable_v<std::remove_reference_t<decltype( function )>> )
            {
                function = std::as_const( same );
                check( function );
                function.assign( same );
                check( function );
                function.assign( same, std::memory_order_release );
                check( function );
                function.publish( same );
                check( function );
            }
            function = std::move( same );
            check( function );
            function.assign( std::move( same ), std::memory_order_release );
            check( function );
            function.publish( std::move( same ) );
            check( function );
        }
    };
    auto const check_empty_and_not
    {
        [ & ]<typename Traits>( std::type_identity<Traits>, auto const target )
        {
            callable<int(), Traits> function;
            assign_to_itself( function, []( auto const & f ){ EXPECT_TRUE( f.empty() ); } );
            function = target;
            assign_to_itself( function, []( auto const & f ){ ASSERT_FALSE( f.empty() ); EXPECT_EQ( f(), 42 ); } );
        }
    };

    auto const p_value{ std::make_shared<int>( 42 ) };
    check_empty_and_not( std::type_identity<self_assignable<default_traits    >>{}, shared_value{ p_value } );
    check_empty_and_not( std::type_identity<self_assignable<default_traits    >>{}, large_target{ .value = 42 } );
    check_empty_and_not( std::type_identity<                std_traits         >{}, shared_value{ p_value } );
    check_empty_and_not( std::type_identity<self_assignable<nofail_copy_traits>>{}, shared_value{ p_value } );
    check_empty_and_not( std::type_identity<self_assignable<plain_copy_traits >>{}, [ p = p_value.get() ]{ return *p; } );
    check_empty_and_not( std::type_identity<self_assignable<plain_move_traits >>{}, [ p = p_value.get() ]{ return *p; } );
    EXPECT_EQ( p_value.use_count(), 1 );
}

TEST( CallableAssignment, FailedAllocationReachesTheCaller )
{
    using exhausted_function_t = callable<int(), exhausted_traits>;

    exhausted_function_t function{ &free_function };
    EXPECT_THROW( function = large_target{}                     , std::bad_alloc );
    EXPECT_EQ   ( function(), 42 );
    EXPECT_THROW( ( exhausted_function_t{ large_target{} } )    , std::bad_alloc );
}
