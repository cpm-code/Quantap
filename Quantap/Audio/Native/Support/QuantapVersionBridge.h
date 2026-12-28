#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapQuantapMaturityAlpha = 0,
    quantapQuantapMaturityBeta = 1,
    quantapQuantapMaturityGold = 2
};

typedef enum QuantapVersionBump : int32_t {
    quantapQuantapVersionBumpRelease __attribute__((swift_name("release"))) = 0,
    quantapQuantapVersionBumpUpdate __attribute__((swift_name("update"))) = 1,
    quantapQuantapVersionBumpBuild __attribute__((swift_name("build"))) = 2
} __attribute__((enum_extensibility(open))) QuantapVersionBump;

typedef struct QuantapVersion {
    int32_t major;
    int32_t minor;
    int32_t revision;
    int32_t hasBuilt;
    char builtBuf[40];
    int32_t hasCommit;
    char gitCommitBuf[48];
    int32_t maturityCode;
} QuantapVersion;

void quantap_version_make(
    int32_t major, int32_t minor, int32_t revision,
    const char* _Nullable built, const char* _Nullable gitCommit, int32_t maturity,
    QuantapVersion* _Nullable out);
int32_t quantap_version_component(const char* _Nullable raw);
int32_t quantap_version_parse_built(const char* _Nullable raw, char* _Nullable out, int cap);
int32_t quantap_version_semver_metadata(const char* _Nullable built, char* _Nullable out, int cap);
int32_t quantap_version_parse(
    const char* _Nullable shortVersion, const char* _Nullable build,
    const char* _Nullable rawBuilt, const char* _Nullable rawMaturity,
    const char* _Nullable gitCommit, QuantapVersion* _Nullable out);
int32_t quantap_version_bumped(QuantapVersion version, int32_t kind, QuantapVersion* _Nullable out);
void quantap_version_built(QuantapVersion version, char* _Nullable out, int cap);
void quantap_version_git_commit(QuantapVersion version, char* _Nullable out, int cap);
void quantap_version_short(QuantapVersion version, char* _Nullable out, int cap);
void quantap_version_build_number(QuantapVersion version, char* _Nullable out, int cap);
void quantap_version_marked(QuantapVersion version, char* _Nullable out, int cap);
void quantap_version_display(QuantapVersion version, char* _Nullable out, int cap);
void quantap_version_git_tag(QuantapVersion version, char* _Nullable out, int cap);
void quantap_version_semver(QuantapVersion version, char* _Nullable out, int cap);
void quantap_version_about_commit_line(const char* _Nullable raw, char* _Nullable out, int cap);
void quantap_version_log_line(int32_t ok, QuantapVersion version, char* _Nullable out, int cap);
int32_t quantap_version_file_parse(const char* _Nullable text, QuantapVersion* _Nullable out);
int32_t quantap_version_file_setting(const char* _Nullable text, int32_t maturity, char* _Nullable out, int cap);
int32_t quantap_version_file_applying(const char* _Nullable text, int32_t kind, char* _Nullable out, int cap);

QUANTAP_C_BRIDGE_END
