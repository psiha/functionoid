// A target which fits the small object buffer needs no memory, any other gets
// its memory from the given allocator.

#include <psi/functionoid/functionoid.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <memory>

namespace {

int allocations;
int deallocations;

template <typename T>
struct counting_allocator
{
    using value_type = T;

    counting_allocator() = default;
    template <typename U> counting_allocator( counting_allocator<U> const & ) noexcept {}

    T *  allocate  (                std::size_t const n )          { ++allocations  ; return std::allocator<T>{}.allocate( n ); }
    void deallocate( T * const p  , std::size_t const n ) noexcept { ++deallocations; std::allocator<T>{}.deallocate( p, n ); }

    template <typename U> bool operator==( counting_allocator<U> const & ) const noexcept { return true; }
};

template <std::size_t size>
struct sum
{
    std::array<std::byte, size> state{};
    int operator()( int const x, int const y ) const { return x + y; }
};

template <std::size_t size>
struct sum_with_destructor : sum<size>
{
    ~sum_with_destructor() {}
};

int difference( int const x, int const y ) { return x - y; }

using function_t = psi::functionoid::callable<int( int, int )>;

template <typename Target>
void check( Target const target, int const expected_result, int const expected_allocations )
{
    allocations = deallocations = 0;
    {
        function_t function;
        function.assign( target, counting_allocator<int>{} );
        EXPECT_EQ( function( 5, 3 ), expected_result      );
        EXPECT_EQ( allocations     , expected_allocations );
        EXPECT_EQ( deallocations   , 0                    );
        function.clear();
        EXPECT_EQ( deallocations   , expected_allocations );

        function_t const constructed{ target, counting_allocator<int>{} };
        EXPECT_EQ( constructed( 5, 3 ), expected_result          );
        EXPECT_EQ( allocations        , expected_allocations * 2 );
    }
    EXPECT_EQ( deallocations, allocations );
}

struct throws_on_copy
{
    explicit throws_on_copy( int const v ) : value{ v } {}
    throws_on_copy( throws_on_copy const & other ) : value{ other.value } { if ( enabled ) throw 1; }

    int operator()( int, int ) const { return value; }

    int                        value;
    std::array<std::byte, 256> state{};

    static inline bool enabled{ false };
};

} // namespace

TEST( CallableAllocator, SmallTarget            ) { check( sum                <1  >{}, 8, 0 ); }
TEST( CallableAllocator, SmallNonTrivialTarget  ) { check( sum_with_destructor<1  >{}, 8, 0 ); }
TEST( CallableAllocator, LargeTarget            ) { check( sum                <256>{}, 8, 1 ); }
TEST( CallableAllocator, LargeNonTrivialTarget  ) { check( sum_with_destructor<256>{}, 8, 1 ); }
TEST( CallableAllocator, FunctionPointer        ) { check( &difference               , 2, 0 ); }

TEST( CallableAllocator, SwapDoesNotCopyLargeTargets )
{
    throws_on_copy::enabled = false;
    function_t left { throws_on_copy{ 1 } };
    function_t right{ throws_on_copy{ 2 } };
    throws_on_copy::enabled = true;
    left.swap( right );
    throws_on_copy::enabled = false;
    EXPECT_EQ( left ( 0, 0 ), 2 );
    EXPECT_EQ( right( 0, 0 ), 1 );
}
