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
