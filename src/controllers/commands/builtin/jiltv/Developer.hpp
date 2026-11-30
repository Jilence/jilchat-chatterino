// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

class QString;

namespace chatterino {

struct CommandContext;

}

namespace chatterino::commands {

/// /jiltv-dev: turns the hidden JilTV developer mode on or off.
QString jiltvDeveloper(const CommandContext &ctx);

/// /jiltv-preview <link> | off | all-off: in developer mode, everyone in the
/// current chat wears the draft behind a secret preview link.
QString jiltvPreview(const CommandContext &ctx);

}  // namespace chatterino::commands
