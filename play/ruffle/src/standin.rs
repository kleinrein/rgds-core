//! Stand-in servers: the online services Flash games saved to (and the studios ran) are gone, so a game that kept its
//! save on a server can't save at all any more. Here the core answers those calls itself, from a file in the game's
//! save folder, the way the server did: the game sends and gets back the same values, and never knows.
//!
//! Each server is a `Gateway` (where the game sent its calls, and which service), answered by a handler for that
//! game or that service. Flash Remoting (AMF0 over HTTP, `NetConnection.call`, AMFPHP and the like) is what they
//! speak so far; a game is added with its gateway and a handler written from what it sends and reads back.
//!
//! Sword and Sandals II (3RD-sense, 2007): gladiators lived on www.playaholics.com/amfphp/gateway.php, service
//! `swords2`. Read from the game's own ActionScript (its `data_send`, `handleResult`, the church's `save_character`
//! and the load screen): a gladiator is its DNA array (the hero's comma-separated DNA split, field 0 the name, 24 the
//! level, 99 the user, 100 the character's id; `handleResult` preloads _root and _global in r1 and r2), and
//!   max_character(user)     -> how many are saved (the title screen offers loading when one is)
//!   get_character(user)     -> the saved arrays, at most ten, as the game sent them
//!   new_character(dna)      -> the gladiator as saved (the game takes its id from field 100 of the answer)
//!   update_character(dna)   -> the id of the one saved over (field 100)
//!   delete_character(id)    -> how many are left
//! An answer starting with "false" is the game's own failure.

use std::path::PathBuf;

use flash_lso::packet::{Message, Packet};
use flash_lso::types::{AMFVersion, ECMAArrayObjectValue, Element, ObjectId, Value};
use url::Url;

/// Where a game sent its calls: the gateway's host and path, and the service its calls name ("swords2" in
/// "swords2.get_character").
struct Gateway {
    host: &'static str,
    path: &'static str,
    service: &'static str,
    handler: fn(&mut Store, &str, &[Value]) -> Result<Value, String>,
}

const GATEWAYS: &[Gateway] = &[Gateway {
    host: "www.playaholics.com",
    path: "/amfphp/gateway.php",
    service: "swords2",
    handler: swords2,
}];

pub struct StandIns {
    root: PathBuf,
}

impl StandIns {
    /// `root`: the game's save folder; each service keeps `server/<host>/<service>.amf` there.
    pub fn new(root: PathBuf) -> Self {
        Self { root }
    }

    /// The answer to a request the game made, when a stand-in serves its address; None leaves it to the network
    /// (that is, to the game's own files).
    pub fn answer(&self, url: &Url, body: Option<&[u8]>) -> Option<Vec<u8>> {
        let host = url.host_str()?;
        let gateways: Vec<&Gateway> = GATEWAYS.iter().filter(|g| g.host == host && g.path == url.path()).collect();
        if gateways.is_empty() {
            return None;
        }
        let Ok(request) = flash_lso::packet::read::parse(body?) else {
            tracing::warn!("flash: stand-in {host}: not a Flash Remoting call");
            return None;
        };
        let mut messages = Vec::new();
        for message in &request.messages {
            let (service, method) = message.target_uri.rsplit_once('.').unwrap_or(("", &message.target_uri));
            let args = arguments(&message.contents);
            let answer = match gateways.iter().find(|g| g.service == service) {
                Some(g) => {
                    let mut store = Store::open(self.root.join("server").join(host).join(format!("{service}.amf")));
                    let answer = (g.handler)(&mut store, method, &args);
                    if answer.is_ok() && store.changed {
                        store.save();
                    }
                    answer
                }
                None => Err(format!("no service {service}")),
            };
            match &answer {
                Ok(_) => tracing::info!("flash: stand-in {host} {}", message.target_uri),
                Err(e) => tracing::warn!("flash: stand-in {host} {}: {e}", message.target_uri),
            }
            let (suffix, contents) = match answer {
                Ok(value) => ("/onResult", value),
                Err(e) => ("/onStatus", status(&e)),
            };
            messages.push(Message {
                target_uri: format!("{}{suffix}", message.response_uri),
                response_uri: "null".into(),
                contents,
            });
        }
        let packet = Packet { version: AMFVersion::AMF0, headers: Vec::new(), messages };
        flash_lso::packet::write::write_to_bytes(&packet, true).ok()
    }
}

/// A call's arguments: AMF0 sends them as one array.
fn arguments(contents: &Value) -> Vec<Value> {
    match contents {
        Value::StrictArray { values, .. } => values.clone(),
        other => dense(other).unwrap_or_default(),
    }
}

/// An array's values by index, holes undefined: a strict array as it is, an ECMA array (what an AS2 array with gaps
/// or extra keys is sent as) by its numbered keys.
fn dense(value: &Value) -> Option<Vec<Value>> {
    match value {
        Value::StrictArray { values, .. } => Some(values.clone()),
        Value::ECMAArray { data, .. } => {
            let mut out = data.dense.clone();
            let numbered: Vec<(usize, &Value)> =
                data.elements.iter().filter_map(|e| Some((e.name.parse::<usize>().ok()?, &e.value))).collect();
            let len = (data.length as usize).max(numbered.iter().map(|(i, _)| i + 1).max().unwrap_or(0));
            out.resize(len.min(4096), Value::Undefined);
            for (i, v) in numbered {
                if i < out.len() {
                    out[i] = v.clone();
                }
            }
            Some(out)
        }
        _ => None,
    }
}

fn strict(values: Vec<Value>) -> Value {
    Value::StrictArray { id: ObjectId::INVALID, values }
}

/// What onStatus gets for a call that failed: the object a Flash Remoting server sends.
fn status(description: &str) -> Value {
    Value::ECMAArray {
        id: ObjectId::INVALID,
        data: ECMAArrayObjectValue {
            dense: Vec::new(),
            elements: vec![
                Element::new("level", Value::String("error".into())),
                Element::new("code", Value::String("Server.Processing".into())),
                Element::new("description", Value::String(description.into())),
            ],
            length: 0,
        },
    }
}

fn number(value: &Value) -> Option<f64> {
    match value {
        Value::Number(n) => Some(*n),
        Value::Integer(n) => Some(*n as f64),
        Value::String(s) => s.trim().parse().ok(),
        _ => None,
    }
}

/// A service's records: a list of rows (each an array of values), kept as one AMF0 file, written beside and renamed
/// so power lost mid-write keeps the last good copy.
struct Store {
    path: PathBuf,
    rows: Vec<Vec<Value>>,
    changed: bool,
}

impl Store {
    fn open(path: PathBuf) -> Self {
        let rows = std::fs::read(&path)
            .ok()
            .and_then(|bytes| {
                let packet = flash_lso::packet::read::parse(&bytes).ok()?;
                let rows = dense(&packet.messages.first()?.contents)?;
                Some(rows.iter().filter_map(dense).collect())
            })
            .unwrap_or_default();
        Self { path, rows, changed: false }
    }

    fn save(&self) {
        let packet = Packet {
            version: AMFVersion::AMF0,
            headers: Vec::new(),
            messages: vec![Message {
                target_uri: "rows".into(),
                response_uri: String::new(),
                contents: strict(self.rows.iter().cloned().map(strict).collect()),
            }],
        };
        let Ok(bytes) = flash_lso::packet::write::write_to_bytes(&packet, true) else { return };
        if let Some(dir) = self.path.parent() {
            let _ = std::fs::create_dir_all(dir);
        }
        let tmp = self.path.with_extension("amf.tmp");
        if std::fs::write(&tmp, &bytes).is_err() || std::fs::rename(&tmp, &self.path).is_err() {
            tracing::warn!("flash: stand-in: could not write {}", self.path.display());
        }
    }

    #[cfg(test)]
    fn path(&self) -> &std::path::Path {
        &self.path
    }
}

/// Sword and Sandals II's `swords2` service (see the top of this file).
fn swords2(store: &mut Store, method: &str, args: &[Value]) -> Result<Value, String> {
    const ID: usize = 100;
    const MOST: usize = 10;
    let id_of = |row: &[Value]| row.get(ID).and_then(number);
    let count = |store: &Store| Value::Number(store.rows.len() as f64);
    match method {
        "max_character" => Ok(count(store)),
        "get_character" => Ok(strict(store.rows.iter().take(MOST).cloned().map(strict).collect())),
        "new_character" | "update_character" => {
            let mut dna = args.first().and_then(dense).ok_or("no gladiator sent")?;
            if dna.len() <= ID {
                dna.resize(ID + 1, Value::Undefined);
            }
            let id = id_of(&dna);
            let at = match (method, id) {
                ("update_character", Some(id)) => store.rows.iter().position(|r| id_of(r) == Some(id)),
                _ => None,
            };
            let id = match at {
                Some(i) => {
                    let id = id.unwrap_or_default();
                    store.rows[i] = dna.clone();
                    id
                }
                None => {
                    // New (or saved over one that is gone): the next id, at most ten kept as the game allows.
                    if store.rows.len() >= MOST {
                        return Ok(Value::String("false: ten gladiators are saved".into()));
                    }
                    let id = store.rows.iter().filter_map(|r| id_of(r)).fold(0.0, f64::max) + 1.0;
                    dna[ID] = Value::Number(id);
                    store.rows.push(dna.clone());
                    id
                }
            };
            store.changed = true;
            // A new gladiator's answer is the gladiator itself: the game keeps `_global.character_id` from its field
            // 100, and every church save after names that id (an id alone left it undefined, so each save was a new
            // gladiator).
            Ok(if method == "new_character" { dna[ID] = Value::Number(id); strict(dna) } else { Value::Number(id) })
        }
        "delete_character" => {
            let id = args.first().and_then(number).ok_or("no gladiator named")?;
            store.rows.retain(|r| id_of(r) != Some(id));
            store.changed = true;
            // The count, not a message: the game asks how many are left straight after, and takes whichever answer
            // comes first as that.
            Ok(count(store))
        }
        _ => Err(format!("swords2 has no {method}")),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn call(standins: &StandIns, calls: &[(&str, Vec<Value>)]) -> Vec<(String, Value)> {
        let packet = Packet {
            version: AMFVersion::AMF0,
            headers: Vec::new(),
            messages: calls
                .iter()
                .enumerate()
                .map(|(i, (target, args))| Message {
                    target_uri: target.to_string(),
                    response_uri: format!("/{}", i + 1),
                    contents: strict(args.clone()),
                })
                .collect(),
        };
        let bytes = flash_lso::packet::write::write_to_bytes(&packet, true).unwrap();
        let url = Url::parse("http://www.playaholics.com/amfphp/gateway.php").unwrap();
        let answer = standins.answer(&url, Some(&bytes)).expect("served");
        let packet = flash_lso::packet::read::parse(&answer).unwrap();
        packet.messages.into_iter().map(|m| (m.target_uri, m.contents)).collect()
    }

    /// A DNA array as the game sends it: the split string, with the user at 99 and the id at 100 (sparse: an ECMA
    /// array).
    fn dna(name: &str, level: &str, id: Option<f64>) -> Value {
        let mut elements: Vec<Element> =
            (0..30).map(|i| Element::new(i.to_string(), Value::String(format!("v{i}")))).collect();
        elements[0] = Element::new("0", Value::String(name.into()));
        elements[24] = Element::new("24", Value::String(level.into()));
        elements.push(Element::new("99", Value::Number(123.0)));
        elements.push(Element::new("100", id.map(Value::Number).unwrap_or(Value::Undefined)));
        Value::ECMAArray {
            id: ObjectId::INVALID,
            data: ECMAArrayObjectValue { dense: Vec::new(), elements, length: 101 },
        }
    }

    fn rows(v: &Value) -> Vec<Vec<Value>> {
        dense(v).unwrap().iter().map(|r| dense(r).unwrap()).collect()
    }

    #[test]
    fn swords_and_sandals_2_keeps_its_gladiators() {
        let dir = std::env::temp_dir().join(format!("rgds-standin-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        let s = StandIns::new(dir.clone());

        assert_eq!(call(&s, &[("swords2.max_character", vec![Value::Number(123.0)])])[0].1, Value::Number(0.0));
        let made = call(&s, &[("swords2.new_character", vec![dna("Maximus", "1", None)])]);
        assert_eq!(made[0].0, "/1/onResult");
        let made = dense(&made[0].1).unwrap();
        assert_eq!((made[0].clone(), made[100].clone()), (Value::String("Maximus".into()), Value::Number(1.0)));
        call(&s, &[("swords2.new_character", vec![dna("Spartacus", "3", None)])]);

        // Saved again at the church: the same id, the new level; the other one untouched.
        let saved = call(&s, &[("swords2.update_character", vec![dna("Maximus", "7", Some(1.0))])]);
        assert_eq!(saved[0].1, Value::Number(1.0));

        // A new stand-in (the game started again) reads the file back.
        let s = StandIns::new(dir.clone());
        let got = call(&s, &[("swords2.get_character", vec![Value::Number(123.0)]), ("swords2.max_character", vec![])]);
        let list = rows(&got[0].1);
        assert_eq!(list.len(), 2);
        assert_eq!(list[0][0], Value::String("Maximus".into()));
        assert_eq!(list[0][24], Value::String("7".into()));
        assert_eq!(list[0][100], Value::Number(1.0));
        assert_eq!(list[1][0], Value::String("Spartacus".into()));
        assert_eq!(list[1][100], Value::Number(2.0));
        assert_eq!(got[1], ("/2/onResult".to_string(), Value::Number(2.0)));

        assert_eq!(call(&s, &[("swords2.delete_character", vec![Value::Number(1.0)])])[0].1, Value::Number(1.0));
        let list = rows(&call(&s, &[("swords2.get_character", vec![])])[0].1);
        assert_eq!(list.len(), 1);
        assert_eq!(list[0][0], Value::String("Spartacus".into()));
        // A new one after a delete never reuses a live id.
        let made = call(&s, &[("swords2.new_character", vec![dna("Crixus", "1", None)])]);
        assert_eq!(dense(&made[0].1).unwrap()[100], Value::Number(3.0));

        // Unknown calls fail as a server would, and other addresses aren't served at all.
        assert_eq!(call(&s, &[("swords2.buy_sword", vec![])])[0].0, "/1/onStatus");
        assert!(s.answer(&Url::parse("http://example.com/gateway.php").unwrap(), Some(b"x")).is_none());
        assert!(Store::open(dir.join("server/www.playaholics.com/swords2.amf")).path().exists());
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn ten_at_most() {
        let dir = std::env::temp_dir().join(format!("rgds-standin-ten-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        let s = StandIns::new(dir.clone());
        for i in 0..10 {
            call(&s, &[("swords2.new_character", vec![dna(&format!("g{i}"), "1", None)])]);
        }
        let over = call(&s, &[("swords2.new_character", vec![dna("one too many", "1", None)])]);
        assert!(matches!(&over[0].1, Value::String(s) if s.starts_with("false")));
        let _ = std::fs::remove_dir_all(&dir);
    }
}
