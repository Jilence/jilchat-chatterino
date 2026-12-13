//! Zero-copy IRC line scanner. Mirrors libcommuni's
//! `IrcMessageData::fromData` byte for byte, quirks included (empty tags from
//! `;;`, prefix keeps its `:`, two spaces make an empty parameter). Note Qt 6's
//! `QByteArray::left(-1)` is empty, so tags or a prefix without a following
//! space come out empty and only their first byte is consumed.

use memchr::memchr;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Span {
    pub start: u32,
    pub len: u32,
}

impl Span {
    fn new(start: usize, end: usize) -> Self {
        Self {
            start: start as u32,
            len: (end - start) as u32,
        }
    }

    pub fn of<'a>(&self, line: &'a [u8]) -> &'a [u8] {
        &line[self.start as usize..(self.start + self.len) as usize]
    }
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Tag {
    pub key: Span,
    /// Still escaped.
    pub value: Span,
    /// 0 for `key` without `=` (libcommuni stores a null value then).
    pub has_value: u8,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Line {
    pub prefix: Span,
    pub command: Span,
    /// Real counts, may exceed the buffers given to `scan`.
    pub tag_count: u32,
    pub param_count: u32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ScanError {
    Capacity,
    TooLong,
}

pub fn scan(line: &[u8], tags: &mut [Tag], params: &mut [Span]) -> (Line, Result<(), ScanError>) {
    let mut out = Line::default();
    if line.len() > u32::MAX as usize {
        return (out, Err(ScanError::TooLong));
    }
    let len = line.len();
    let space_from = |from: usize| -> usize {
        match memchr(b' ', &line[from..]) {
            Some(i) => from + i,
            None => len,
        }
    };
    let space_at = |from: usize| memchr(b' ', &line[from..]).map(|i| from + i);
    let mut overflow = false;
    let mut pos = 0usize;

    // <tags>
    if line.first() == Some(&b'@') {
        // no space: libcommuni sees no tags and drops one byte
        let end = space_at(1).unwrap_or(1);
        let region = &line[1..end];
        let mut piece_start = 0usize;
        loop {
            let piece_end = match memchr(b';', &region[piece_start..]) {
                Some(i) => piece_start + i,
                None => region.len(),
            };
            let piece = &region[piece_start..piece_end];
            let base = 1 + piece_start;
            let tag = match memchr(b'=', piece) {
                Some(eq) => Tag {
                    key: Span::new(base, base + eq),
                    value: Span::new(base + eq + 1, base + piece.len()),
                    has_value: 1,
                },
                None => Tag {
                    key: Span::new(base, base + piece.len()),
                    value: Span::new(base + piece.len(), base + piece.len()),
                    has_value: 0,
                },
            };
            match tags.get_mut(out.tag_count as usize) {
                Some(slot) => *slot = tag,
                None => overflow = true,
            }
            out.tag_count += 1;
            if piece_end == region.len() {
                break;
            }
            piece_start = piece_end + 1;
        }
        pos = (end + 1).min(len);
    }

    // <prefix>
    if line.get(pos) == Some(&b':') {
        let end = space_at(pos).unwrap_or(pos);
        out.prefix = Span::new(pos, end);
        pos = (end + 1).min(len);
    } else {
        out.prefix = Span::new(pos, pos);
    }

    // <command>
    let end = space_from(pos);
    out.command = Span::new(pos, end);
    pos = (end + 1).min(len);

    // <params>
    while pos < len {
        let param = if line[pos] == b':' {
            let p = Span::new(pos + 1, len);
            pos = len;
            p
        } else {
            let end = space_from(pos);
            let p = Span::new(pos, end);
            pos = (end + 1).min(len);
            p
        };
        match params.get_mut(out.param_count as usize) {
            Some(slot) => *slot = param,
            None => overflow = true,
        }
        out.param_count += 1;
    }

    (out, if overflow { Err(ScanError::Capacity) } else { Ok(()) })
}

/// IRCv3 tag unescaping; unknown `\x` becomes `x`, a trailing `\` is dropped.
pub fn unescape_tag_value(value: &[u8], out: &mut Vec<u8>) {
    out.clear();
    out.reserve(value.len());
    let mut rest = value;
    while let Some(i) = memchr(b'\\', rest) {
        out.extend_from_slice(&rest[..i]);
        match rest.get(i + 1) {
            Some(b':') => out.push(b';'),
            Some(b's') => out.push(b' '),
            Some(b'r') => out.push(b'\r'),
            Some(b'n') => out.push(b'\n'),
            Some(&c) => out.push(c),
            None => {}
        }
        rest = rest.get(i + 2..).unwrap_or(&[]);
    }
    out.extend_from_slice(rest);
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Direct port of libcommuni's QByteArray-based parser.
    #[derive(Debug, PartialEq)]
    struct Parsed {
        tags: Vec<(Vec<u8>, Option<Vec<u8>>)>,
        prefix: Vec<u8>,
        command: Vec<u8>,
        params: Vec<Vec<u8>>,
    }

    fn index_of(s: &[u8], c: u8) -> isize {
        s.iter().position(|&b| b == c).map_or(-1, |i| i as isize)
    }
    // Qt 6: left(n < 0) is empty
    fn left(s: &[u8], n: isize) -> Vec<u8> {
        if n < 0 { Vec::new() } else if n as usize >= s.len() { s.to_vec() } else { s[..n as usize].to_vec() }
    }
    // mid(0, n < 0) is the whole rest
    fn mid0(s: &[u8], n: isize) -> Vec<u8> {
        if n < 0 || n as usize >= s.len() { s.to_vec() } else { s[..n as usize].to_vec() }
    }
    fn remove_front(s: &mut Vec<u8>, n: usize) {
        let n = n.min(s.len());
        s.drain(..n);
    }

    fn reference(data: &[u8]) -> Parsed {
        let mut out = Parsed { tags: vec![], prefix: vec![], command: vec![], params: vec![] };
        let mut process = data.to_vec();
        if process.first() == Some(&b'@') {
            remove_front(&mut process, 1);
            let tags = left(&process, index_of(&process, b' '));
            for tag in tags.split(|&b| b == b';') {
                let idx = index_of(tag, b'=');
                if idx != -1 {
                    out.tags.push((tag[..idx as usize].to_vec(), Some(tag[idx as usize + 1..].to_vec())));
                } else {
                    out.tags.push((tag.to_vec(), None));
                }
            }
            remove_front(&mut process, tags.len() + 1);
        }
        if process.first() == Some(&b':') {
            out.prefix = left(&process, index_of(&process, b' '));
            remove_front(&mut process, out.prefix.len() + 1);
        }
        out.command = mid0(&process, index_of(&process, b' '));
        remove_front(&mut process, out.command.len() + 1);
        while !process.is_empty() {
            if process[0] == b':' {
                remove_front(&mut process, 1);
                out.params.push(std::mem::take(&mut process));
            } else {
                let param = mid0(&process, index_of(&process, b' '));
                remove_front(&mut process, param.len() + 1);
                out.params.push(param);
            }
        }
        out
    }

    fn ours(data: &[u8]) -> Parsed {
        let mut tags = vec![Tag::default(); 256];
        let mut params = vec![Span::default(); 256];
        let (line, res) = scan(data, &mut tags, &mut params);
        res.unwrap();
        Parsed {
            tags: tags[..line.tag_count as usize]
                .iter()
                .map(|t| (t.key.of(data).to_vec(), (t.has_value == 1).then(|| t.value.of(data).to_vec())))
                .collect(),
            prefix: line.prefix.of(data).to_vec(),
            command: line.command.of(data).to_vec(),
            params: params[..line.param_count as usize].iter().map(|p| p.of(data).to_vec()).collect(),
        }
    }

    const CASES: &[&str] = &[
        "",
        "PING",
        "PING :tmi.twitch.tv",
        ":tmi.twitch.tv 001 justinfan :Welcome, GLHF!",
        "@badge-info=;badges=moderator/1;color=#FF0000;display-name=Foo;emotes=25:0-4;id=abc;mod=1;room-id=1;subscriber=0;tmi-sent-ts=1700000000000;turbo=0;user-id=2;user-type=mod :foo!foo@foo.tmi.twitch.tv PRIVMSG #bar :Kappa hello world",
        "@a=b\\sc\\:d;e;f= :x PRIVMSG #c :msg",
        "@;; CMD",
        "@ CMD",
        "@",
        "@only-tags",
        ":only-prefix",
        "@a=b :p",
        ":p",
        ":",
        ": CMD",
        "CMD  a  b :",
        "CMD a b :c d :e",
        "CMD :",
        "CMD ::x",
        ":p CMD a ",
        "@k=v :p",
        "@k=v=w :p CMD",
        "  leading spaces",
        "@a=1;a=2 CMD",
        "@emote-only=1;display-name=日本語 :n!n@n PRIVMSG #c :こんにちは 🎉 ACTION",
    ];

    #[test]
    fn matches_libcommuni_semantics() {
        for case in CASES {
            assert_eq!(ours(case.as_bytes()), reference(case.as_bytes()), "line: {case:?}");
        }
    }

    #[test]
    fn matches_on_generated_lines() {
        let alphabet = b"@:; =ab\\";
        let mut state = 0x9e3779b97f4a7c15u64;
        for _ in 0..200_000 {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            let len = (state % 24) as usize;
            let mut line = Vec::with_capacity(len);
            let mut s = state;
            for _ in 0..len {
                s = s.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
                line.push(alphabet[(s >> 59) as usize % alphabet.len()]);
            }
            assert_eq!(ours(&line), reference(&line), "line: {:?}", String::from_utf8_lossy(&line));
        }
    }

    #[test]
    fn reports_capacity() {
        let line = b"@a;b;c CMD x y z";
        let mut tags = [Tag::default(); 2];
        let mut params = [Span::default(); 1];
        let (out, res) = scan(line, &mut tags, &mut params);
        assert_eq!(res, Err(ScanError::Capacity));
        assert_eq!(out.tag_count, 3);
        assert_eq!(out.param_count, 3);
        assert_eq!(tags[1].key.of(line), b"b");
        assert_eq!(params[0].of(line), b"x");
    }

    #[test]
    fn unescapes() {
        let mut out = Vec::new();
        for (input, expected) in [
            (&b"a\\sb\\:c\\\\d\\re\\nf"[..], &b"a b;c\\d\re\nf"[..]),
            (b"plain", b"plain"),
            (b"trailing\\", b"trailing"),
            (b"\\x", b"x"),
            (b"", b""),
        ] {
            unescape_tag_value(input, &mut out);
            assert_eq!(out, expected);
        }
    }
}
