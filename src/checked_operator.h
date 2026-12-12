#ifndef CHECKED_OPERATOR_H
#define CHECKED_OPERATOR_H

#include <cstdint>
#include <limits>

static inline bool checked_add(int64_t x, int64_t y, int64_t *result)
{
#if defined(_MSC_VER)
	// Check before computing: overflowing signed arithmetic is undefined in C++.
	constexpr int64_t min = std::numeric_limits<int64_t>::min();
	constexpr int64_t max = std::numeric_limits<int64_t>::max();
	if ((y > 0 && x > max - y) || (y < 0 && x < min - y)) return false;
	*result = x + y;
	return true;
#else
	return !__builtin_add_overflow(x, y, result);
#endif
}

static inline bool checked_sub(int64_t x, int64_t y, int64_t *result)
{
#if defined(_MSC_VER)
	constexpr int64_t min = std::numeric_limits<int64_t>::min();
	constexpr int64_t max = std::numeric_limits<int64_t>::max();
	if ((y < 0 && x > max + y) || (y > 0 && x < min + y)) return false;
	*result = x - y;
	return true;
#else
	return !__builtin_sub_overflow(x, y, result);
#endif
}

static inline bool checked_mul(int64_t x, int64_t y, int64_t *result)
{
#if defined(_MSC_VER)
	constexpr int64_t min = std::numeric_limits<int64_t>::min();
	constexpr int64_t max = std::numeric_limits<int64_t>::max();
	if (x != 0 && y != 0) {
		if (x > 0) {
			if (y > 0 ? x > max / y : y < min / x) return false;
		} else {
			if (y > 0 ? x < min / y : x < max / y) return false;
		}
	}
	*result = x * y;
	return true;
#else
	return !__builtin_mul_overflow(x, y, result);
#endif
}


#endif // CHECKED_OPERATOR_H
