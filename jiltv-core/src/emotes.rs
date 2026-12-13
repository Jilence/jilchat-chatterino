//! Immutable emote-name index: names in one UTF-16 arena (QString's encoding,
//! so C++ looks words up in place) plus an open-addressing table.

#[derive(Clone, Copy)]
struct Slot {
    hash: u32,
    id: u32,
}

const EMPTY: u32 = u32::MAX;

pub struct EmoteIndex {
    slots: Box<[Slot]>,
    mask: usize,
    arena: Box<[u16]>,
    offsets: Box<[u32]>,
    len: usize,
}

/// Not DoS resistant; names come from the user's emote providers.
#[inline]
fn hash(name: &[u16]) -> u32 {
    const K0: u64 = 0xa076_1d64_78bd_642f;
    const K1: u64 = 0xe703_7ed1_a0b4_28db;
    let mut h = K0 ^ (name.len() as u64).wrapping_mul(K1);
    let mut chunks = name.chunks_exact(4);
    for c in &mut chunks {
        let v = (c[0] as u64) | (c[1] as u64) << 16 | (c[2] as u64) << 32 | (c[3] as u64) << 48;
        let m = (h ^ v) as u128 * K1 as u128;
        h = (m as u64) ^ ((m >> 64) as u64);
    }
    let mut tail = 0u64;
    for (i, &c) in chunks.remainder().iter().enumerate() {
        tail |= (c as u64) << (16 * i);
    }
    let m = (h ^ tail ^ K0) as u128 * K1 as u128;
    let h = (m as u64) ^ ((m >> 64) as u64);
    (h ^ (h >> 32)) as u32
}

impl EmoteIndex {
    /// Id = position in `names`; for duplicates the first wins.
    pub fn new<'a, I>(names: I) -> Self
    where
        I: IntoIterator<Item = &'a [u16]>,
        I::IntoIter: ExactSizeIterator,
    {
        let names = names.into_iter();
        let count = names.len();
        let capacity = (count * 2).next_power_of_two().max(8);
        let mut index = EmoteIndex {
            slots: vec![Slot { hash: 0, id: EMPTY }; capacity].into_boxed_slice(),
            mask: capacity - 1,
            arena: Box::default(),
            offsets: Box::default(),
            len: 0,
        };
        let mut arena = Vec::new();
        let mut offsets = Vec::with_capacity(count + 1);
        offsets.push(0u32);
        for name in names {
            arena.extend_from_slice(name);
            offsets.push(arena.len() as u32);
        }
        index.arena = arena.into_boxed_slice();
        index.offsets = offsets.into_boxed_slice();
        for id in 0..count as u32 {
            let name = index.name(id);
            let h = hash(name);
            if index.find_hashed(name, h).is_some() {
                continue;
            }
            let mut i = h as usize & index.mask;
            while index.slots[i].id != EMPTY {
                i = (i + 1) & index.mask;
            }
            index.slots[i] = Slot { hash: h, id };
            index.len += 1;
        }
        index
    }

    fn name(&self, id: u32) -> &[u16] {
        let id = id as usize;
        &self.arena[self.offsets[id] as usize..self.offsets[id + 1] as usize]
    }

    #[inline]
    fn find_hashed(&self, name: &[u16], h: u32) -> Option<u32> {
        let mut i = h as usize & self.mask;
        loop {
            let slot = self.slots[i];
            if slot.id == EMPTY {
                return None;
            }
            if slot.hash == h && self.name(slot.id) == name {
                return Some(slot.id);
            }
            i = (i + 1) & self.mask;
        }
    }

    #[inline]
    pub fn find(&self, name: &[u16]) -> Option<u32> {
        if self.len == 0 {
            return None;
        }
        self.find_hashed(name, hash(name))
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn memory_bytes(&self) -> usize {
        self.slots.len() * std::mem::size_of::<Slot>()
            + self.arena.len() * 2
            + self.offsets.len() * 4
    }
}

/// First hit in precedence order (e.g. personal, channel, global), hashing once.
pub fn find_first(indices: &[&EmoteIndex], name: &[u16]) -> Option<(usize, u32)> {
    if indices.iter().all(|i| i.is_empty()) {
        return None;
    }
    let h = hash(name);
    indices
        .iter()
        .enumerate()
        .find_map(|(n, index)| (!index.is_empty()).then(|| index.find_hashed(name, h)).flatten().map(|id| (n, id)))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn utf16(s: &str) -> Vec<u16> {
        s.encode_utf16().collect()
    }

    #[test]
    fn finds_every_name_and_nothing_else() {
        let names: Vec<Vec<u16>> = (0..5000).map(|i| utf16(&format!("Emote{i}"))).collect();
        let index = EmoteIndex::new(names.iter().map(|n| n.as_slice()));
        assert_eq!(index.len(), 5000);
        for (i, name) in names.iter().enumerate() {
            assert_eq!(index.find(name), Some(i as u32));
        }
        assert_eq!(index.find(&utf16("Emote5000")), None);
        assert_eq!(index.find(&utf16("emote1")), None, "case-sensitive");
        assert_eq!(index.find(&utf16("")), None);
    }

    #[test]
    fn first_duplicate_wins() {
        let names = [utf16("KEKW"), utf16("OMEGALUL"), utf16("KEKW")];
        let index = EmoteIndex::new(names.iter().map(|n| n.as_slice()));
        assert_eq!(index.len(), 2);
        assert_eq!(index.find(&utf16("KEKW")), Some(0));
    }

    #[test]
    fn unicode_and_empty_names() {
        let names = [utf16("🎉party"), utf16("日本"), utf16("")];
        let index = EmoteIndex::new(names.iter().map(|n| n.as_slice()));
        assert_eq!(index.find(&utf16("🎉party")), Some(0));
        assert_eq!(index.find(&utf16("日本")), Some(1));
        assert_eq!(index.find(&utf16("")), Some(2));
    }

    #[test]
    fn empty_index() {
        let index = EmoteIndex::new(std::iter::empty::<&[u16]>().collect::<Vec<_>>());
        assert!(index.is_empty());
        assert_eq!(index.find(&utf16("x")), None);
    }

    #[test]
    fn chain_respects_order() {
        let a = EmoteIndex::new([utf16("x"), utf16("y")].iter().map(|n| n.as_slice()));
        let b = EmoteIndex::new([utf16("y"), utf16("z")].iter().map(|n| n.as_slice()));
        assert_eq!(find_first(&[&a, &b], &utf16("y")), Some((0, 1)));
        assert_eq!(find_first(&[&a, &b], &utf16("z")), Some((1, 1)));
        assert_eq!(find_first(&[&b, &a], &utf16("y")), Some((0, 0)));
        assert_eq!(find_first(&[&a, &b], &utf16("w")), None);
    }
}
