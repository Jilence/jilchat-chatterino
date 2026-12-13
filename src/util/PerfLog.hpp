#pragma once

namespace chatterino {

/// Diagnostics: with JILCHAT_PERF_LOG=<file>, writes all DebugCount values as
/// CSV once a second. Without it, nothing runs.
void startPerfLogIfRequested();

}  // namespace chatterino
