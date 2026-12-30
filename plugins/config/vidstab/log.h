// The messages of vid.stab 1.1.2 do not compile with Visual Studio when they have no arguments.
// Included before its files, this corrects the macros.
#pragma once
#include "vidstabdefines.h"
#undef vs_log_error
#undef vs_log_warn
#undef vs_log_info
#undef vs_log_msg
#define vs_log_error(tag, format, ...) vs_log(VS_ERROR_TYPE, tag, format, ##__VA_ARGS__)
#define vs_log_warn(tag, format, ...) vs_log(VS_WARN_TYPE, tag, format, ##__VA_ARGS__)
#define vs_log_info(tag, format, ...) vs_log(VS_INFO_TYPE, tag, format, ##__VA_ARGS__)
#define vs_log_msg(tag, format, ...) vs_log(VS_MSG_TYPE, tag, format, ##__VA_ARGS__)
