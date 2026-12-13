//! jiltv-core, Copyright 2026 JilTV (https://jiltv.app), Apache-2.0.
//! Users must keep the attribution in NOTICE. No Qt dependency, so mobile
//! clients can reuse it.

#![deny(unsafe_op_in_unsafe_fn)]

pub mod emotes;
pub mod ffi;
pub mod irc;

/// Bump on incompatible changes to include/jiltv_core.h.
pub const ABI_VERSION: u32 = 1;
