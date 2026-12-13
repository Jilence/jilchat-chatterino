//! C ABI (include/jiltv_core.h). Pointers are borrowed for the call only,
//! except index handles (freed with `jiltv_emote_index_free`). Release builds
//! abort on panic, so nothing unwinds into C++.

use crate::emotes::EmoteIndex;
use crate::irc;
use std::slice;

/// # Safety
/// `ptr` must point to `len` readable, initialized elements for `'a`.
unsafe fn borrow<'a, T>(ptr: *const T, len: usize) -> Option<&'a [T]> {
    if len == 0 {
        return Some(&[]);
    }
    if ptr.is_null() {
        return None;
    }
    // SAFETY: the caller guarantees `ptr` points to `len` valid elements
    Some(unsafe { slice::from_raw_parts(ptr, len) })
}

/// # Safety
/// `ptr` must point to `len` writable elements for `'a`, not aliased.
unsafe fn borrow_mut<'a, T>(ptr: *mut T, len: usize) -> Option<&'a mut [T]> {
    if len == 0 {
        return Some(&mut []);
    }
    if ptr.is_null() {
        return None;
    }
    // SAFETY: the caller guarantees `ptr` points to `len` writable elements
    Some(unsafe { slice::from_raw_parts_mut(ptr, len) })
}

#[no_mangle]
pub extern "C" fn jiltv_core_abi_version() -> u32 {
    crate::ABI_VERSION
}

pub const JILTV_OK: i32 = 0;
pub const JILTV_ERR_CAPACITY: i32 = 1;
pub const JILTV_ERR_INVALID: i32 = -1;

/// # Safety
/// `data` must point to `len` bytes; `out` to one writable `JiltvIrcLine`;
/// `tags`/`params` to `tag_cap`/`param_cap` writable elements.
#[no_mangle]
pub unsafe extern "C" fn jiltv_irc_scan(
    data: *const u8,
    len: usize,
    out: *mut irc::Line,
    tags: *mut irc::Tag,
    tag_cap: u32,
    params: *mut irc::Span,
    param_cap: u32,
) -> i32 {
    // SAFETY: forwarded caller guarantees
    let (Some(line), Some(tags), Some(params)) = (unsafe { borrow(data, len) }, unsafe {
        borrow_mut(tags, tag_cap as usize)
    }, unsafe {
        borrow_mut(params, param_cap as usize)
    }) else {
        return JILTV_ERR_INVALID;
    };
    if out.is_null() {
        return JILTV_ERR_INVALID;
    }
    let (result, status) = irc::scan(line, tags, params);
    // SAFETY: checked non-null, caller guarantees it is writable
    unsafe { out.write(result) };
    match status {
        Ok(()) => JILTV_OK,
        Err(irc::ScanError::Capacity) => JILTV_ERR_CAPACITY,
        Err(irc::ScanError::TooLong) => JILTV_ERR_INVALID,
    }
}

/// # Safety
/// `offsets` must point to `count + 1` values, `names` to at least
/// `offsets[count]` code units.
#[no_mangle]
pub unsafe extern "C" fn jiltv_emote_index_new(
    names: *const u16,
    offsets: *const u32,
    count: usize,
) -> *mut EmoteIndex {
    let Some(count1) = count.checked_add(1) else {
        return std::ptr::null_mut();
    };
    // SAFETY: caller guarantees `offsets` has `count + 1` elements
    let Some(offsets) = (unsafe { borrow(offsets, count1) }) else {
        return std::ptr::null_mut();
    };
    let total = offsets[count] as usize;
    if offsets.windows(2).any(|w| w[0] > w[1]) || offsets[0] != 0 {
        return std::ptr::null_mut();
    }
    // SAFETY: caller guarantees `names` has `offsets[count]` elements
    let Some(names) = (unsafe { borrow(names, total) }) else {
        return std::ptr::null_mut();
    };
    let index = EmoteIndex::new(
        offsets
            .windows(2)
            .map(|w| &names[w[0] as usize..w[1] as usize])
            .collect::<Vec<_>>(),
    );
    Box::into_raw(Box::new(index))
}

/// # Safety
/// `index` must come from `jiltv_emote_index_new` and not be used again.
#[no_mangle]
pub unsafe extern "C" fn jiltv_emote_index_free(index: *mut EmoteIndex) {
    if !index.is_null() {
        // SAFETY: created by Box::into_raw in jiltv_emote_index_new
        drop(unsafe { Box::from_raw(index) });
    }
}

/// # Safety
/// `index` must be a live index or null; `name` must point to `len` code
/// units.
#[no_mangle]
pub unsafe extern "C" fn jiltv_emote_index_find(
    index: *const EmoteIndex,
    name: *const u16,
    len: usize,
) -> i64 {
    // SAFETY: caller guarantees `index` is live or null
    let Some(index) = (unsafe { index.as_ref() }) else {
        return -1;
    };
    // SAFETY: caller guarantees `name` has `len` code units
    let Some(name) = (unsafe { borrow(name, len) }) else {
        return -1;
    };
    index.find(name).map_or(-1, i64::from)
}

/// # Safety
/// `indices` must point to `count` pointers that are null or live indices;
/// `name` must point to `len` code units.
#[no_mangle]
pub unsafe extern "C" fn jiltv_emote_index_find_first(
    indices: *const *const EmoteIndex,
    count: usize,
    name: *const u16,
    len: usize,
    which: *mut u32,
) -> i64 {
    // SAFETY: caller guarantees both buffers
    let (Some(indices), Some(name)) = (unsafe { borrow(indices, count) }, unsafe { borrow(name, len) }) else {
        return -1;
    };
    const MAX_CHAIN: usize = 8;
    let mut chain: [&EmoteIndex; MAX_CHAIN] = [EMPTY_INDEX.get(); MAX_CHAIN];
    let mut positions = [0u32; MAX_CHAIN];
    let mut n = 0;
    for (pos, &ptr) in indices.iter().enumerate() {
        // SAFETY: caller guarantees live or null
        if let Some(index) = unsafe { ptr.as_ref() } {
            if n == MAX_CHAIN {
                break;
            }
            chain[n] = index;
            positions[n] = pos as u32;
            n += 1;
        }
    }
    match crate::emotes::find_first(&chain[..n], name) {
        Some((at, id)) => {
            if !which.is_null() {
                // SAFETY: checked non-null, caller guarantees writable
                unsafe { which.write(positions[at]) };
            }
            i64::from(id)
        }
        None => -1,
    }
}

/// # Safety
/// `index` must be a live index or null.
#[no_mangle]
pub unsafe extern "C" fn jiltv_emote_index_len(index: *const EmoteIndex) -> usize {
    // SAFETY: caller guarantees `index` is live or null
    unsafe { index.as_ref() }.map_or(0, EmoteIndex::len)
}

/// # Safety
/// `index` must be a live index or null.
#[no_mangle]
pub unsafe extern "C" fn jiltv_emote_index_memory(index: *const EmoteIndex) -> usize {
    // SAFETY: caller guarantees `index` is live or null
    unsafe { index.as_ref() }.map_or(0, EmoteIndex::memory_bytes)
}

struct EmptyIndex(std::sync::OnceLock<EmoteIndex>);
impl EmptyIndex {
    fn get(&self) -> &EmoteIndex {
        self.0.get_or_init(|| EmoteIndex::new(Vec::<&[u16]>::new()))
    }
}
static EMPTY_INDEX: EmptyIndex = EmptyIndex(std::sync::OnceLock::new());

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn index_roundtrip_through_c_abi() {
        let names: Vec<u16> = "KappaPogChampLUL".encode_utf16().collect();
        let offsets = [0u32, 5, 13, 16];
        unsafe {
            let index = jiltv_emote_index_new(names.as_ptr(), offsets.as_ptr(), 3);
            assert!(!index.is_null());
            assert_eq!(jiltv_emote_index_len(index), 3);
            let pog: Vec<u16> = "PogChamp".encode_utf16().collect();
            assert_eq!(jiltv_emote_index_find(index, pog.as_ptr(), pog.len()), 1);
            assert_eq!(jiltv_emote_index_find(index, pog.as_ptr(), 3), -1);
            let chain = [std::ptr::null(), index as *const EmoteIndex];
            let mut which = 99;
            assert_eq!(
                jiltv_emote_index_find_first(chain.as_ptr(), 2, pog.as_ptr(), pog.len(), &mut which),
                1
            );
            assert_eq!(which, 1);
            jiltv_emote_index_free(index);
        }
    }

    #[test]
    fn rejects_invalid_input() {
        unsafe {
            assert!(jiltv_emote_index_new(std::ptr::null(), std::ptr::null(), 0).is_null());
            let bad = [0u32, 5, 2];
            let names = [0u16; 5];
            assert!(jiltv_emote_index_new(names.as_ptr(), bad.as_ptr(), 2).is_null());
            assert_eq!(jiltv_emote_index_find(std::ptr::null(), std::ptr::null(), 0), -1);
            let mut line = irc::Line::default();
            assert_eq!(
                jiltv_irc_scan(std::ptr::null(), 3, &mut line, std::ptr::null_mut(), 0, std::ptr::null_mut(), 0),
                JILTV_ERR_INVALID
            );
            assert_eq!(
                jiltv_irc_scan(b"PING".as_ptr(), 4, &mut line, std::ptr::null_mut(), 0, std::ptr::null_mut(), 0),
                JILTV_OK
            );
            assert_eq!(line.command, irc::Span { start: 0, len: 4 });
        }
    }
}
