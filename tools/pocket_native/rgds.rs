//! RG DS Core's shared game menu (RG DS OS): the launcher's runtime
//! (runtime/game_menu.py there) talks to the engine through files beside
//! RGDS_CONTROL_FILE, as it does with its other engines.
//!
//! - `<control>`: "token command" lines. quit, quit-discard and save-quit end
//!   the game (Pocket Native keeps no save states: the games save
//!   themselves), save and load are turned down, the rest answered unknown.
//! - `<control>.result`: the answer, "token=..." and "state=...".
//! - `<control>.blocked`: while it is there the game holds still and the
//!   menu's picture, RGDS_OVERLAY_FILE, goes over both panels.
//! - `<control>.capture`: a picture of each 3DS screen, as 32-bit BMPs
//!   `<control>.capture-top.bmp` and `-bottom.bmp`, for the menu's backdrop
//!   and the album.
//!
//! RGDS_OVERLAY_FILE is shared memory the menu draws into: a 64-byte header
//! (magic, width, height, sequence, visible, slot, reserved[10]), then two
//! slots of two 640x480 premultiplied RGBA panels, top then bottom. An odd
//! sequence is a slot being written; reserved[0] takes back the sequence
//! shown.

use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::time::{Duration, Instant};

use zakuro_gpu::{Overlay, OverlayMesh, OverlayTexture, OverlayVertex};

const MAGIC: u32 = 0x5247_4453;
const HEAD: usize = 64;
pub const PANEL_W: usize = 640;
pub const PANEL_H: usize = 480;
const PANEL_BYTES: usize = PANEL_W * PANEL_H * 4;
const BYTES: usize = HEAD + PANEL_BYTES * 4;
/// the overlay's textures, apart from the frontend's own (1 to 4)
const TOP_TEXTURE: u64 = 0x5247_4400;
const BOTTOM_TEXTURE: u64 = 0x5247_4401;

/// what the game loop does after a poll.
#[derive(Debug, Default, Clone, Copy, PartialEq, Eq)]
pub struct Poll {
    /// the menu is up: run nothing, show its picture
    pub held: bool,
    /// the game ends
    pub quit: bool,
    /// both screens are wanted as pictures
    pub capture: bool,
}

/// a command of the control file, as the engine takes it.
#[derive(Debug, PartialEq, Eq)]
pub enum Command {
    Quit,
    Refuse(&'static str),
}

/// what a command does here, and the state answered for one that ends the
/// game is "quit" (the menu waits for the process to end, not the answer).
pub fn command(what: &str) -> Command {
    match what {
        "quit" | "quit-discard" | "save-quit" | "park" => Command::Quit,
        "save" => Command::Refuse("save-failed"),
        "load" => Command::Refuse("load-failed"),
        _ if what.starts_with("fps:") || what == "fast-forward" => Command::Refuse("unavailable"),
        _ if what.starts_with("shader:") => Command::Refuse("shader-failed"),
        _ if what.starts_with("play-graphics:") => Command::Refuse("play-graphics-failed"),
        _ => Command::Refuse("unknown"),
    }
}

/// the token and command of a control file's text, when there is one.
pub fn parse(text: &str) -> Option<(&str, &str)> {
    let line = text.lines().next()?.trim();
    let (token, what) = line.split_once(char::is_whitespace)?;
    let what = what.trim();
    (!token.is_empty() && !what.is_empty()).then_some((token, what))
}

pub struct Bridge {
    control: PathBuf,
    block: PathBuf,
    result: PathBuf,
    capture: PathBuf,
    last_token: String,
    polled: Option<Instant>,
    held: bool,
    overlay: Option<Shared>,
    overlay_path: Option<PathBuf>,
    shown: Option<Arc<Overlay>>,
    seen: u32,
}

impl Bridge {
    /// the bridge when the launcher started this game, RGDS_CONTROL_FILE set.
    pub fn start() -> Option<Bridge> {
        let control = PathBuf::from(std::env::var_os("RGDS_CONTROL_FILE").filter(|v| !v.is_empty())?);
        let with = |suffix: &str| PathBuf::from(format!("{}{suffix}", control.display()));
        log::info!("rgds: the launcher's menu, through {}", control.display());
        let mut bridge = Bridge {
            block: with(".blocked"),
            result: with(".result"),
            capture: with(".capture"),
            control,
            last_token: String::new(),
            polled: None,
            held: false,
            overlay: None,
            overlay_path: std::env::var_os("RGDS_OVERLAY_FILE").filter(|v| !v.is_empty()).map(PathBuf::from),
            shown: None,
            seen: 0,
        };
        // a command left from before this game started is not for it
        if let Some((token, _)) = std::fs::read_to_string(&bridge.control).ok().as_deref().and_then(parse) {
            bridge.last_token = token.to_owned();
        }
        Some(bridge)
    }

    fn answer(&self, token: &str, state: &str) {
        let pending = PathBuf::from(format!("{}.tmp", self.result.display()));
        if std::fs::write(&pending, format!("token={token}\nstate={state}\n")).is_ok() {
            let _ = std::fs::rename(&pending, &self.result);
        }
        log::info!("rgds: {token} {state}");
    }

    /// the files, looked at every 25 ms at most.
    pub fn poll(&mut self) -> Poll {
        let now = Instant::now();
        if self.polled.is_some_and(|at| now - at < Duration::from_millis(25)) {
            return Poll { held: self.held, ..Poll::default() };
        }
        self.polled = Some(now);
        let mut poll = Poll::default();
        if let Some((token, what)) = std::fs::read_to_string(&self.control).ok().as_deref().and_then(parse) {
            if token != self.last_token {
                self.last_token = token.to_owned();
                log::info!("rgds: command {token} {what}");
                match command(what) {
                    Command::Quit => {
                        self.answer(token, "quit");
                        poll.quit = true;
                    }
                    Command::Refuse(state) => self.answer(token, state),
                }
            }
        }
        let held = self.block.exists();
        if held != self.held {
            log::info!("rgds: {}", if held { "held for the menu" } else { "playing on" });
            self.held = held;
            if !held {
                self.shown = None;
            }
        }
        poll.held = held;
        poll.capture = self.capture.exists();
        poll
    }

    /// the menu's picture over both panels, when there is a new one to show
    /// (none: what was shown last stays).
    pub fn menu_overlay(&mut self, layout: (u32, u32), stacked: bool) -> Option<Arc<Overlay>> {
        if self.overlay.is_none() {
            self.overlay = self.overlay_path.as_deref().and_then(Shared::open);
        }
        let shared = self.overlay.as_ref()?;
        let (sequence, panels) = shared.read(self.seen)?;
        self.seen = sequence;
        let overlay = Arc::new(panels_overlay(&panels, layout, stacked));
        self.shown = Some(overlay.clone());
        Some(overlay)
    }

    /// tells the menu the picture it published went up.
    pub fn shown(&self) {
        if let Some(shared) = &self.overlay {
            shared.acknowledge(self.seen);
        }
    }

    /// the last menu picture made, to show again.
    pub fn last_overlay(&self) -> Option<Arc<Overlay>> {
        self.shown.clone()
    }

    /// writes the capture's pictures and takes the request away.
    pub fn write_capture(&self, top: (&[u8], u32, u32), bottom: (&[u8], u32, u32)) {
        for (name, (pixels, width, height)) in [("top", top), ("bottom", bottom)] {
            let path = PathBuf::from(format!("{}-{name}.bmp", self.capture.display()));
            let pending = PathBuf::from(format!("{}.pending", path.display()));
            if std::fs::write(&pending, bmp(pixels, width, height)).is_ok() {
                let _ = std::fs::rename(&pending, &path);
            }
        }
        let _ = std::fs::remove_file(&self.capture);
        log::info!("rgds: captured both screens");
    }
}

/// a 32-bit BMP of RGBA pixels, top row first, as the launcher reads them
/// (runtime/menu_snapshot.py): BGRA, bottom row first, opaque.
pub fn bmp(rgba: &[u8], width: u32, height: u32) -> Vec<u8> {
    let bytes = (width * height * 4) as usize;
    let mut out = Vec::with_capacity(54 + bytes);
    out.extend_from_slice(b"BM");
    out.extend_from_slice(&(54 + bytes as u32).to_le_bytes());
    out.extend_from_slice(&[0; 4]);
    out.extend_from_slice(&54u32.to_le_bytes());
    out.extend_from_slice(&40u32.to_le_bytes());
    out.extend_from_slice(&(width as i32).to_le_bytes());
    out.extend_from_slice(&(height as i32).to_le_bytes());
    out.extend_from_slice(&1u16.to_le_bytes());
    out.extend_from_slice(&32u16.to_le_bytes());
    out.extend_from_slice(&[0; 24]);
    for row in rgba.chunks(width as usize * 4).take(height as usize).rev() {
        for pixel in row.chunks(4) {
            out.extend_from_slice(&[pixel[2], pixel[1], pixel[0], 255]);
        }
    }
    out.resize(54 + bytes, 0);
    out
}

/// the two panels' pictures as an overlay over the whole layout: on two
/// stacked panels the top picture over the top one and the bottom picture
/// over the bottom one, on one panel the top picture alone.
pub fn panels_overlay(panels: &[Vec<u8>; 2], (width, height): (u32, u32), stacked: bool) -> Overlay {
    let (w, h) = (width as f32, height as f32);
    let places: Vec<(u64, [f32; 4])> = if stacked {
        vec![(TOP_TEXTURE, [0.0, 0.0, w, h / 2.0]), (BOTTOM_TEXTURE, [0.0, h / 2.0, w, h])]
    } else {
        vec![(TOP_TEXTURE, [0.0, 0.0, w, h])]
    };
    let textures = places
        .iter()
        .map(|&(id, _)| OverlayTexture {
            id,
            offset: Some([0, 0]),
            size: [PANEL_W as u32, PANEL_H as u32],
            pixels: panels[(id - TOP_TEXTURE) as usize].clone(),
            linear: true,
        })
        .collect();
    let meshes = places
        .iter()
        .map(|&(id, [left, top, right, bottom])| {
            let corner = |x: f32, y: f32, u: f32, v: f32| OverlayVertex { position: [x, y], uv: [u, v], color: [255; 4] };
            OverlayMesh {
                texture: id,
                clip: [left as u32, top as u32, right as u32, bottom as u32],
                vertices: vec![corner(left, top, 0.0, 0.0), corner(right, top, 1.0, 0.0), corner(right, bottom, 1.0, 1.0), corner(left, bottom, 0.0, 1.0)],
                indices: vec![0, 1, 2, 0, 2, 3],
            }
        })
        .collect();
    Overlay { textures, meshes, free: Vec::new(), whole: true, bottom: false }
}

/// the menu's shared memory, mapped.
struct Shared {
    map: *mut u8,
}

// SAFETY: the mapping is only read and its atomics written through this
// struct, which the game loop alone has.
unsafe impl Send for Shared {}

impl Shared {
    fn open(path: &Path) -> Option<Shared> {
        use std::os::unix::io::AsRawFd;
        let file = std::fs::OpenOptions::new().read(true).write(true).open(path).ok()?;
        if file.metadata().ok()?.len() != BYTES as u64 {
            return None;
        }
        // SAFETY: a shared mapping of the whole file, which is BYTES long
        let map = unsafe { libc::mmap(std::ptr::null_mut(), BYTES, libc::PROT_READ | libc::PROT_WRITE, libc::MAP_SHARED, file.as_raw_fd(), 0) };
        (map != libc::MAP_FAILED).then_some(Shared { map: map.cast() })
    }

    fn word(&self, index: usize) -> &std::sync::atomic::AtomicU32 {
        // SAFETY: the header's words, inside the mapping and aligned
        unsafe { &*self.map.add(index * 4).cast::<std::sync::atomic::AtomicU32>() }
    }

    /// the newest complete picture after seen: its sequence and both panels.
    fn read(&self, seen: u32) -> Option<(u32, [Vec<u8>; 2])> {
        use std::sync::atomic::Ordering::Acquire;
        if self.word(0).load(Acquire) != MAGIC || self.word(1).load(Acquire) != PANEL_W as u32 || self.word(2).load(Acquire) != PANEL_H as u32 {
            return None;
        }
        let sequence = self.word(3).load(Acquire);
        if self.word(4).load(Acquire) == 0 || sequence == 0 || sequence & 1 == 1 || sequence == seen {
            return None;
        }
        let slot = self.word(5).load(Acquire) as usize;
        if slot > 1 {
            return None;
        }
        // SAFETY: the slot's two panels, inside the mapping
        let at = unsafe { std::slice::from_raw_parts(self.map.add(HEAD + slot * PANEL_BYTES * 2), PANEL_BYTES * 2) };
        let panels = [at[..PANEL_BYTES].to_vec(), at[PANEL_BYTES..].to_vec()];
        // written over while it was read: the next poll takes it
        (self.word(3).load(Acquire) == sequence).then_some((sequence, panels))
    }

    fn acknowledge(&self, sequence: u32) {
        self.word(6).store(sequence, std::sync::atomic::Ordering::Release);
    }
}

impl Drop for Shared {
    fn drop(&mut self) {
        // SAFETY: the mapping made in open
        unsafe { libc::munmap(self.map.cast(), BYTES) };
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn commands_end_the_game_or_are_turned_down() {
        for quit in ["quit", "quit-discard", "save-quit", "park"] {
            assert_eq!(command(quit), Command::Quit);
        }
        assert_eq!(command("save"), Command::Refuse("save-failed"));
        assert_eq!(command("load"), Command::Refuse("load-failed"));
        assert_eq!(command("shader:3"), Command::Refuse("shader-failed"));
        assert_eq!(command("cheat:1"), Command::Refuse("unknown"));
    }

    #[test]
    fn a_control_line_is_a_token_and_a_command() {
        assert_eq!(parse("123-4 quit-discard\n"), Some(("123-4", "quit-discard")));
        assert_eq!(parse("token play-graphics:0:1:off"), Some(("token", "play-graphics:0:1:off")));
        assert_eq!(parse("lonely\n"), None);
        assert_eq!(parse(""), None);
    }

    #[test]
    fn a_bmp_is_bgra_bottom_row_first() {
        let rgba = [1, 2, 3, 9, 4, 5, 6, 9];
        let out = bmp(&rgba, 1, 2);
        assert_eq!(&out[..2], b"BM");
        assert_eq!(out.len(), 54 + 8);
        assert_eq!(&out[54..], &[6, 5, 4, 255, 3, 2, 1, 255]);
    }

    #[test]
    fn stacked_panels_get_a_picture_each() {
        let panels = [vec![0; PANEL_BYTES], vec![0; PANEL_BYTES]];
        let two = panels_overlay(&panels, (640, 960), true);
        assert!(two.whole);
        assert_eq!(two.meshes.len(), 2);
        assert_eq!(two.meshes[1].clip, [0, 480, 640, 960]);
        // pixels always written: a texture kept from the last time the menu
        // was up is only updated when given a place
        assert!(two.textures.iter().all(|texture| texture.offset == Some([0, 0])));
        let one = panels_overlay(&panels, (640, 480), false);
        assert_eq!(one.meshes.len(), 1);
        assert_eq!(one.textures[0].offset, Some([0, 0]));
    }

    #[test]
    fn the_shared_picture_is_read_when_whole() {
        let dir = std::env::temp_dir().join(format!("rgds-overlay-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("menu.frame");
        let mut bytes = vec![0u8; BYTES];
        for (index, value) in [MAGIC, 640, 480, 4, 1, 1].iter().enumerate() {
            bytes[index * 4..index * 4 + 4].copy_from_slice(&value.to_le_bytes());
        }
        bytes[HEAD + PANEL_BYTES * 2] = 7; // slot 1's top panel
        bytes[HEAD + PANEL_BYTES * 3] = 8; // and its bottom one
        std::fs::write(&path, &bytes).unwrap();
        let shared = Shared::open(&path).unwrap();
        let (sequence, panels) = shared.read(0).unwrap();
        assert_eq!((sequence, panels[0][0], panels[1][0]), (4, 7, 8));
        assert!(shared.read(4).is_none(), "seen already");
        shared.acknowledge(4);
        drop(shared);
        assert_eq!(u32::from_le_bytes(std::fs::read(&path).unwrap()[24..28].try_into().unwrap()), 4);
        let _ = std::fs::remove_dir_all(&dir);
    }
}
