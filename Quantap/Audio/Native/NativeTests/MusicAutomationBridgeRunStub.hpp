#pragma once

/// Native test stub counters: every Music script that would set the player
/// position to 0:00 is counted (the stub never runs it).
int quantap_music_automation_test_zero_seek_runs();
void quantap_music_automation_test_zero_seek_reset();
void quantap_music_automation_test_set_reply(const char* reply);
