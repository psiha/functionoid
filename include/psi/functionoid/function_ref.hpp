#pragma once
////////////////////////////////////////////////////////////////////////////////
/// \file function_ref.hpp
/// Non-owning type-erased callable — Psi.Functionoid's `std::function_ref` slot.
///
/// \b Optimization: trivial callables that fit in a single pointer are stored
/// inline in the ref's data word (no indirection). Larger or non-trivial targets
/// are invoked through a pointer to the caller's object; lifetime stays external.
///
/// \b Exception tunneling: C APIs, V8, and other embedder callbacks require
/// `noexcept` function pointers and cannot propagate C++ exceptions. A callable
/// that may throw is first wrapped with `make_exception_tunneling_callable`, in
/// a variable of the caller, and that wrapper is given to `make_c_callback`: the
/// exported thunk is `noexcept`, the wrapper catches into `std::exception_ptr`
/// and returns a default `R` (or `void`), and the caller calls
/// `check_failure()` after the foreign API returns to rethrow.
////////////////////////////////////////////////////////////////////////////////
#include <boost/assert.hpp>

#include <concepts>
#include <cstring>
#include <exception>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
//------------------------------------------------------------------------------
namespace psi::functionoid {
//------------------------------------------------------------------------------

template <typename Sig>
class function_ref;

template <bool ne, typename R, typename... Args>
class [[ clang::trivial_abi ]] function_ref<R( Args... ) noexcept( ne )>
{
public:
    constexpr function_ref() = default;

    /// Whether \c F is a \c function_ref whose target this one can take over as
    /// it is: one of this type, or, for a signature that may throw, one of the
    /// same signature with \c noexcept, or a class derived from either (its own
    /// call operator, if any, is not used). A \c function_ref of any other signature
    /// is a callable like any other: this one refers to that object, which has
    /// to outlive it, and calls whatever it holds at the time of the call.
    template <typename F>
    static bool constexpr takes_target_of
    {
        std::derived_from<std::remove_cvref_t<F>, function_ref> ||
        std::derived_from<std::remove_cvref_t<F>, function_ref<R( Args... ) noexcept>>
    };

    /// Whether \c make_c_callback stores \c F by value in the data word instead
    /// of pointing at the caller's object — i.e. whether this ref borrows at all.
    template <typename F>
    static bool constexpr stored_inline
    {
        std::is_trivially_copy_constructible_v<std::remove_reference_t<F>> &&
        ( sizeof( std::remove_reference_t<F> ) <= sizeof( void * ) )
    };

    /// Whether \c F can be called with this signature. False, and not an error,
    /// for a type that is no callable: overload resolution also asks about such
    /// types, for example when a class with a constructor that takes a
    /// \c function_ref is copied.
    template <typename F>
    static bool constexpr invocable_as
    {
        requires { requires( noexcept( std::declval<F &>()( std::declval<Args>()... ) ) >= ne ); }
    };

    /// Borrowing overload: the target stays where the caller put it, so it must
    /// outlive this ref — hence \c lifetimebound.
    template <typename F>
    function_ref( F && callable [[ clang::lifetimebound ]] ) noexcept
    requires ( !takes_target_of<F> && invocable_as<F> && !stored_inline<F> )
    {
        bind( callable );
    }

    /// Copying overload: a trivially copyable callable that fits the data word is
    /// COPIED into this ref, which therefore borrows nothing — so binding a
    /// temporary (a lambda built in the argument, a function pointer) is safe and
    /// must not be diagnosed. It needs to be a separate overload because
    /// `[[clang::lifetimebound]]` cannot be applied conditionally.
    template <typename F>
    function_ref( F && callable ) noexcept
    requires ( !takes_target_of<F> && invocable_as<F> && stored_inline<F> )
    {
        bind( callable );
    }

    /// Takes over the target of a \c function_ref of the \c noexcept signature.
    /// Copies and moves of this type are the implicit, trivial ones. The result
    /// refers to what \c other refers to, which \c lifetimebound tells the compiler.
    template <std::derived_from<function_ref<R( Args... ) noexcept>> Source>
    constexpr function_ref( Source const other [[ clang::lifetimebound ]] ) noexcept
    requires ( !ne )
    {
        function_ref<R( Args... ) noexcept> const & source{ other };
        function_ = source.function_;
        data_     = source.data_;
    }

    template <typename... CallArgs>
    [[ gnu::always_inline ]]
    decltype( auto ) operator()( CallArgs &&... args ) const noexcept( ne )
    {
        BOOST_ASSERT_MSG( function_, "function_ref called with null function" );
        return function_( data_, std::forward<CallArgs>( args )... );
    }

    explicit constexpr operator bool() const noexcept { return function_ != nullptr; }

    /// Wraps a potentially-throwing callable for export through a `noexcept`
    /// C-style or embedder callback. Exceptions are captured in \c exception;
    /// call \c check_failure() after the foreign API returns to rethrow.
    template <typename Target>
    struct exception_tunneling_callable
    {
        mutable Target             target;
        mutable std::exception_ptr exception{};

        template <typename... CallArgs>
        [[ gnu::always_inline ]]
        R operator()( CallArgs &&... args ) const noexcept
        {
            try { return std::invoke_r<R>( target, std::forward<CallArgs>( args )... ); }
            catch ( ... ) {
                exception = std::current_exception();
                return R();
            }
        }

        void check_failure() const
        {
            if ( exception ) [[ unlikely ]] {
                std::rethrow_exception( exception );
            }
        }
    }; // struct exception_tunneling_callable

    /// Whether \c make_exception_tunneling_callable stores \c F by value: a
    /// temporary, a function (as a pointer), or a small, non const lvalue that
    /// copies without throwing. It refers to every other lvalue.
    template <typename F>
    static bool constexpr owned_by_wrapper
    {
        !std::is_lvalue_reference_v<F> ||
        (
            !std::is_const_v<std::remove_reference_t<F>> &&
            std::is_nothrow_constructible_v<std::decay_t<F>, F> &&
            ( sizeof( std::decay_t<F> ) < 4 * sizeof( void * ) )
        )
    };

    /// Borrowing overload: the callable has to outlive the wrapper.
    template <typename F>
    static auto make_exception_tunneling_callable( F && callable [[ clang::lifetimebound ]] ) noexcept
    requires ( !owned_by_wrapper<F> )
    {
        // A member cannot be both mutable and a reference.
        return exception_tunneling_callable<std::reference_wrapper<std::remove_reference_t<F>>>{ callable };
    }

    /// Owning overload, without \c lifetimebound, as with the constructors.
    template <typename F>
    static auto make_exception_tunneling_callable( F && callable ) noexcept
    requires ( owned_by_wrapper<F> )
    {
        return exception_tunneling_callable<std::decay_t<F>>{ std::forward<F>( callable ) };
    }

    /// Builds the `(data, thunk)` pair stored in this ref. The bytes of trivial
    /// callables that fit in \c data_ are copied into it; otherwise the thunk
    /// dereferences a pointer to the caller's object.
    ///
    /// A callable that may throw is refused for a \c noexcept signature: its
    /// wrapper would be a temporary of this function, gone when the pair is used.
    /// The caller keeps the wrapper instead:
    /// \code
    /// auto       wrapper { Ref::make_exception_tunneling_callable( callable ) };
    /// auto const callback{ Ref::make_c_callback( wrapper ) };
    /// c_api( callback.second, callback.first );
    /// wrapper.check_failure();
    /// \endcode
    template <typename F>
    static auto make_c_callback( F && callable [[ clang::lifetimebound ]] ) noexcept
    requires ( !takes_target_of<F> && invocable_as<F> && !stored_inline<F> )
    {
        using Callable = std::remove_reference_t<F>;
        return std::pair{
            const_cast<void *>( static_cast<void const *>( std::addressof( callable ) ) ),
            []( void * const pF, Args... args ) noexcept( ne ) -> R {
                return ( *static_cast<Callable *>( pF ) )( std::forward<Args>( args )... );
            }
        };
    }

    /// The pair of a \c function_ref whose target can be taken over: it refers to
    /// what that one refers to and not to the object passed here. It is null for
    /// an empty one.
    template <typename Source>
    static constexpr auto make_c_callback( Source const callable [[ clang::lifetimebound ]] ) noexcept
    requires ( takes_target_of<Source> )
    {
        function_ref const ref{ callable };
        return std::pair<void *, R (*)( void *, Args... ) noexcept( ne )>{ ref.data_, ref.function_ };
    }

    /// A temporary wrapper of this \c function_ref type is refused: the pair
    /// would point to it, and nobody could call its \c check_failure().
    template <typename Target>
    static void make_c_callback( exception_tunneling_callable<Target> && ) = delete;

    /// Copying overload, without \c lifetimebound, as with the constructors.
    template <typename F>
    static auto make_c_callback( F && callable ) noexcept
    requires ( invocable_as<F> && stored_inline<F> )
    {
        using Callable = std::remove_reference_t<F>;
        // The word is a void * and is read as one, so it gets the bytes of the
        // callable (an empty one has none) and not the callable itself.
        void * data{};
        if constexpr ( !std::is_empty_v<Callable> ) {
            std::memcpy( &data, std::addressof( callable ), sizeof( callable ) );
        }
        return std::pair{
            data,
            []( void * f, Args... args ) noexcept( ne ) -> R {
                // A union starts without the callable: memcpy() creates it.
                // It copies the whole word: that is one register.
                union copy { copy() noexcept {} void * word; std::remove_const_t<Callable> target; } copied;
                std::memcpy( &copied.word, &f, sizeof( f ) );
                return static_cast<Callable &>( copied.target )( std::forward<Args>( args )... );
            }
        };
    }

private:
    template <typename>
    friend class function_ref;

    template <typename F>
    void bind( F & callable ) noexcept
    {
        auto const cb{ make_c_callback( callable ) };
        data_     = cb.first;
        function_ = static_cast<decltype( function_ )>( cb.second );
    }

private:
    R ( *function_ )( void *, Args... ) noexcept( ne ){};
    void * data_{};
}; // class function_ref

//------------------------------------------------------------------------------
} // namespace psi::functionoid
//------------------------------------------------------------------------------
