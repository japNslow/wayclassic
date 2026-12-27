//! Edify `META-INF/com/google/android/updater-script` symlink & permission extractor.
//! Ported from AEmulator's `Importer.kt` (https://github.com/uxazu/aemulator, GPL-3.0).

use std::fs;
use std::os::unix::fs::{symlink, PermissionsExt};
use std::path::Path;

#[derive(Debug, Default)]
pub struct ScriptActions {
    pub symlinks: Vec<(String, String)>, // (target, guest_link_path)
    pub exec_paths: Vec<String>,
}

fn quoted_args(block: &str) -> Vec<String> {
    let mut out = Vec::new();
    let mut chars = block.chars();
    while let Some(c) = chars.next() {
        if c == '"' {
            let mut s = String::new();
            for ch in chars.by_ref() {
                if ch == '"' { break; }
                s.push(ch);
            }
            out.push(s);
        }
    }
    out
}

pub fn parse_updater_script(script: &str) -> ScriptActions {
    let mut res = ScriptActions::default();
    let cleaned: String = script.lines().map(|l| l.split('#').next().unwrap_or("")).collect::<Vec<_>>().join("\n");
    for stmt in cleaned.split(';') {
        let t = stmt.trim();
        if let Some(rest) = t.strip_prefix("symlink") {
            let args = quoted_args(rest);
            if args.len() >= 2 {
                for link in &args[1..] { res.symlinks.push((args[0].clone(), link.clone())); }
            }
        } else if t.starts_with("set_perm") || t.starts_with("set_metadata") {
            let args = quoted_args(t);
            if let Some(p) = args.iter().find(|a| a.starts_with('/')) { res.exec_paths.push(p.clone()); }
        }
    }
    res
}

pub fn apply_script_actions(rootfs: &Path, actions: &ScriptActions) -> usize {
    let mut made = 0;
    for (target, link) in &actions.symlinks {
        let rel = link.trim_start_matches('/');
        if rel.is_empty() || rel.contains("..") { continue; }
        let dst = rootfs.join(rel);
        if let Some(p) = dst.parent() { let _ = fs::create_dir_all(p); }
        let _ = fs::remove_file(&dst);
        if symlink(target, &dst).is_ok() { made += 1; }
    }
    for p in &actions.exec_paths {
        let f = rootfs.join(p.trim_start_matches('/'));
        if f.is_file() {
            if let Ok(m) = fs::metadata(&f) {
                let mut perms = m.permissions();
                perms.set_mode(perms.mode() | 0o755);
                let _ = fs::set_permissions(&f, perms);
            }
        }
    }
    made
}
