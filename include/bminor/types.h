// types.h - type expressions of the B-Minor type system.
//
// A Type is an immutable tree (shared through TypePtr):
//   atomic  : integer | boolean | char | string
//   void    : only as a function return type
//   array   : element type + size (-1 for an unsized `array []` parameter)
//   function: return type + parameter types
//   error   : produced after a semantic error; it is compatible with everything so
//             that a single mistake does not cause a cascade of follow-up errors.
#pragma once

#include <memory>
#include <string>
#include <vector>

namespace bminor {

struct Type;
using TypePtr = std::shared_ptr<const Type>;

struct Type {
    enum class Kind { Integer, Boolean, Char, String, Void, Array, Function, Error };

    Kind kind = Kind::Error;
    TypePtr element;              // Array
    long long size = -1;          // Array: number of elements, -1 = unsized (array [])
    TypePtr ret;                  // Function
    std::vector<TypePtr> params;  // Function

    static TypePtr integer();
    static TypePtr boolean();
    static TypePtr character();
    static TypePtr string();
    static TypePtr voidType();
    static TypePtr error();
    static TypePtr array(TypePtr element, long long size);
    static TypePtr function(TypePtr ret, std::vector<TypePtr> params);

    bool is(Kind k) const { return kind == k; }
    bool isError() const { return kind == Kind::Error; }
    bool isAtomic() const {
        return kind == Kind::Integer || kind == Kind::Boolean || kind == Kind::Char ||
               kind == Kind::String;
    }
    bool containsError() const;   // true if this type or any part of it is Error

    // B-Minor spelling: "integer", "array [5] integer", "function integer (char, boolean)".
    std::string str() const;
    // Function signature in arrow form, e.g. "(integer, char) -> boolean".
    std::string signature() const;
};

// Exact structural equality (array sizes must match too).
bool typeEquals(const Type& a, const Type& b);

// Can a value of type `arg` be passed to a parameter of type `param`?  Same as
// typeEquals, except that an unsized array parameter (`array [] T`) accepts an
// array of T of any size.
bool argCompatible(const Type& param, const Type& arg);

}  // namespace bminor
