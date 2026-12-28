#pragma once

#ifdef __cplusplus
#define QUANTAP_EXTERN_C_BEGIN extern "C" {
#define QUANTAP_EXTERN_C_END }
#else
#define QUANTAP_EXTERN_C_BEGIN
#define QUANTAP_EXTERN_C_END
#endif

#ifdef __clang__
#define QUANTAP_ASSUME_NONNULL_BEGIN _Pragma("clang assume_nonnull begin")
#define QUANTAP_ASSUME_NONNULL_END _Pragma("clang assume_nonnull end")
#else
#define QUANTAP_ASSUME_NONNULL_BEGIN
#define QUANTAP_ASSUME_NONNULL_END
#endif

#define QUANTAP_C_BRIDGE_BEGIN QUANTAP_EXTERN_C_BEGIN QUANTAP_ASSUME_NONNULL_BEGIN
#define QUANTAP_C_BRIDGE_END QUANTAP_ASSUME_NONNULL_END QUANTAP_EXTERN_C_END

/// RT-contract annotation (`[[clang::nonblocking]]` + `noexcept`); linted by `scripts/check-rt-contract.py`.
/// `__has_cpp_attribute` guard skips cppcheck.
#if defined(__cplusplus)
#if defined(__has_cpp_attribute) && !defined(__CPPCHECK__)
#if __has_cpp_attribute(clang::nonblocking)
#define QUANTAP_RT noexcept [[clang::nonblocking]]
#else
#define QUANTAP_RT noexcept
#endif
#else
#define QUANTAP_RT noexcept
#endif
#else
#define QUANTAP_RT
#endif
