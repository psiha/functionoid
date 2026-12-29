// A target which does not fit the small object buffer is stored in memory taken
// from its allocator. If constructing it there throws, only what has been
// constructed may be destroyed and the memory has to go back to the allocator.

#include <psi/functionoid/functionoid.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {

int  live_blocks;
int  live_targets;
bool fail_target_construction;
bool fail_allocator_construction;

struct construction_failure : std::runtime_error
{
    construction_failure() : std::runtime_error{ "construction failure" } {}
};

template <typename T>
struct counting_allocator
{
    using value_type = T;

    counting_allocator() = default;
    template <typename U> counting_allocator( counting_allocator<U> const & ) noexcept {}

    T *  allocate  ( std::size_t const n ) { ++live_blocks; return std::allocator<T>{}.allocate( n ); }
    void deallocate( T * const p, std::size_t const n ) noexcept { --live_blocks; std::allocator<T>{}.deallocate( p, n ); }

    // The allocator stored beside the target is constructed through this.
    template <typename U, typename Source>
        requires std::is_same_v<U, counting_allocator<typename U::value_type>>
    void construct( U * const p, Source const & source )
    {
        if ( fail_allocator_construction )
            throw construction_failure{};
        ::new ( static_cast<void *>( p ) ) U( source );
    }

    friend bool operator==( counting_allocator, counting_allocator ) noexcept { return true; }
};

// Owns memory through a plain pointer (a smart pointer would leave itself empty)
// so that AddressSanitizer reports destroying a target which was never
// constructed (or destroying one twice).
template <bool nothrow_copy, bool nothrow_move>
struct heap_target
{
    int *     payload;
    std::byte padding[ 256 ]{};

    heap_target() : payload{ new int{ 42 } } { ++live_targets; }
    heap_target( heap_target const & other ) noexcept( nothrow_copy ) : payload{ clone<nothrow_copy>( other ) } { ++live_targets; }
    heap_target( heap_target       && other ) noexcept( nothrow_move ) : payload{ clone<nothrow_move>( other ) } { ++live_targets; }
    ~heap_target() { delete payload; --live_targets; }

    // Fails after the payload has been allocated, as a constructor with more
    // than one member would.
    template <bool nothrow>
    static int * clone( heap_target const & other ) noexcept( nothrow )
    {
        auto p_copy{ std::make_unique<int>( *other.payload ) };
        if constexpr ( !nothrow )
            if ( fail_target_construction )
                throw construction_failure{};
        return p_copy.release();
    }

    int operator()() const { return *payload; }
};

using throwing_copy_target = heap_target<false, true >;
using throwing_move_target = heap_target<true , false>;

// Writes to the small object buffer before it fails.
struct small_throwing_target
{
    std::uintptr_t written{ 42 };

    small_throwing_target() = default;
    small_throwing_target( small_throwing_target const & ) { throw construction_failure{}; }
    small_throwing_target( small_throwing_target      && ) noexcept {}

    int operator()() const { return static_cast<int>( written ); }
};

// Copied as bytes, to memory from the allocator.
struct large_trivial_target
{
    std::array<std::byte, 256> padding{};
    int operator()() const { return 42; }
};

struct trivially_moved_traits : psi::functionoid::default_traits
{
    static constexpr auto moveable = psi::functionoid::support_level::trivial;
};

using function_t = psi::functionoid::callable<int()>;
static_assert( !function_t::requires_allocation<small_throwing_target> );
static_assert(  function_t::requires_allocation<large_trivial_target > );

class CallableExceptionSafety : public ::testing::Test
{
protected:
    void SetUp() override
    {
        live_blocks                 = 0;
        live_targets                = 0;
        fail_target_construction    = false;
        fail_allocator_construction = false;
    }
    void TearDown() override
    {
        EXPECT_EQ( live_blocks , 0 );
        EXPECT_EQ( live_targets, 0 );
    }
};

} // namespace

TEST_F( CallableExceptionSafety, ThrowingTargetCopyOnAssignment )
{
    throwing_copy_target target;
    function_t function;
    fail_target_construction = true;
    EXPECT_THROW( function.assign( target, counting_allocator<throwing_copy_target>{} ), construction_failure );
    EXPECT_TRUE( function.empty() );
    EXPECT_EQ( live_blocks , 0 );
    EXPECT_EQ( live_targets, 1 ); // the source
}

TEST_F( CallableExceptionSafety, ThrowingTargetCopyOnConstruction )
{
    throwing_copy_target target;
    fail_target_construction = true;
    EXPECT_THROW( ( function_t{ target, counting_allocator<throwing_copy_target>{} } ), construction_failure );
    EXPECT_EQ( live_blocks , 0 );
    EXPECT_EQ( live_targets, 1 );
}

TEST_F( CallableExceptionSafety, ThrowingTargetMove )
{
    throwing_move_target target;
    function_t function;
    fail_target_construction = true;
    EXPECT_THROW( function.assign( std::move( target ), counting_allocator<throwing_move_target>{} ), construction_failure );
    EXPECT_TRUE( function.empty() );
    EXPECT_EQ( live_blocks , 0 );
    EXPECT_EQ( live_targets, 1 );
}

TEST_F( CallableExceptionSafety, ThrowingCopyOfCallable )
{
    function_t source;
    source.assign( throwing_copy_target{}, counting_allocator<throwing_copy_target>{} );
    function_t destination;
    destination.assign( throwing_copy_target{}, counting_allocator<throwing_copy_target>{} );
    fail_target_construction = true;

    EXPECT_THROW( function_t{ std::as_const( source ) }, construction_failure );
    EXPECT_THROW( destination = std::as_const( source ), construction_failure );

    ASSERT_FALSE( destination.empty() ); // keeps its target
    EXPECT_EQ( destination(), 42 );
    EXPECT_EQ( source     (), 42 );
    EXPECT_EQ( live_blocks , 2 );
    EXPECT_EQ( live_targets, 2 );
    destination.clear();
    source     .clear();
}

TEST_F( CallableExceptionSafety, ThrowingAllocatorConstruction )
{
    throwing_copy_target target;
    function_t function;
    fail_allocator_construction = true;
    EXPECT_THROW( function.assign( target, counting_allocator<throwing_copy_target>{} ), construction_failure );
    EXPECT_TRUE( function.empty() );
    EXPECT_EQ( live_blocks , 0 );
    EXPECT_EQ( live_targets, 1 );
}

// The buffer of an empty callable may hold anything: what a failed constructor
// has written or the bytes of an earlier target.
TEST_F( CallableExceptionSafety, LargeTargetAfterAThrowingSmallOne )
{
    small_throwing_target const target;
    function_t function;
    EXPECT_THROW( function.publish( target ), construction_failure );
    EXPECT_TRUE( function.empty() );
    function.publish( large_trivial_target{} );
    EXPECT_EQ( function(), 42 );
}

TEST_F( CallableExceptionSafety, LargeTargetAfterAClearedSmallOne )
{
    std::uintptr_t value{ 1 };
    psi::functionoid::callable<int(), trivially_moved_traits> function{ [ value ]{ return static_cast<int>( value ); } };
    EXPECT_EQ( function(), 1 );
    function.clear();
    function.publish( large_trivial_target{} );
    EXPECT_EQ( function(), 42 );
}
