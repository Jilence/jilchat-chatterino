// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

class QString;

namespace chatterino {

struct CommandContext;

}

namespace chatterino::commands {

QString jiltvOpenMenu(const CommandContext &ctx);
QString jiltvAddEmote(const CommandContext &ctx);
QString jiltvRemoveEmote(const CommandContext &ctx);
QString jiltvReplaceEmote(const CommandContext &ctx);

}  // namespace chatterino::commands
