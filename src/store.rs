use std::collections::BTreeMap;
use std::env;
use std::fs;
use std::io;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone)]
pub struct ImageMeta {
    pub id: String,
    pub name: String,
    pub release: String,
    pub api: u32,
    pub abi: String,
    pub skin: String,
    pub brand: String,
    pub model: String,
    pub width: u32,
    pub height: u32,
    pub binder_mode: String, // "binderfs" (API 21+) or "binder32" (API < 21)
    pub bootclasspath: String,
    pub source_file: String,
}

#[derive(Debug, Clone)]
pub struct ImagePaths {
    pub base: PathBuf,
    pub rootfs: PathBuf,
    pub upper: PathBuf,
    pub work: PathBuf,
    pub merged: PathBuf,
    pub run: PathBuf,
    pub snapshots: PathBuf,
    pub shared: PathBuf,
    pub meta_file: PathBuf,
    pub services_file: PathBuf,
}

pub fn data_root() -> PathBuf {
    if let Ok(p) = env::var("WAYCLASSIC_HOME") {
        return PathBuf::from(p);
    }
    let home = env::var("HOME").unwrap_or_else(|_| ".".into());
    PathBuf::from(home).join(".local/share/wayclassic")
}

impl ImagePaths {
    pub fn for_id(id: &str) -> Self {
        let base = data_root().join("images").join(id);
        Self {
            rootfs: base.join("rootfs"),
            upper: base.join("upper"),
            work: base.join("work"),
            merged: base.join("merged"),
            run: base.join("run"),
            snapshots: base.join("snapshots"),
            shared: base.join("shared"),
            meta_file: base.join("meta.kv"),
            services_file: base.join("services.tsv"),
            base,
        }
    }

    pub fn ensure_dirs(&self) -> io::Result<()> {
        for d in [&self.rootfs, &self.upper, &self.work, &self.merged, &self.run, &self.snapshots, &self.shared] {
            fs::create_dir_all(d)?;
        }
        Ok(())
    }
}

pub fn save_meta(path: &Path, m: &ImageMeta) -> io::Result<()> {
    let body = format!(
        "id={}\nname={}\nrelease={}\napi={}\nabi={}\nskin={}\nbrand={}\nmodel={}\nwidth={}\nheight={}\nbinder_mode={}\nbootclasspath={}\nsource_file={}\n",
        m.id, m.name, m.release, m.api, m.abi, m.skin, m.brand, m.model, m.width, m.height, m.binder_mode, m.bootclasspath, m.source_file
    );
    fs::write(path, body)
}

pub fn load_meta(path: &Path) -> io::Result<ImageMeta> {
    let text = fs::read_to_string(path)?;
    let mut kv = BTreeMap::new();
    for line in text.lines() {
        if let Some((k, v)) = line.split_once('=') { kv.insert(k.trim().to_string(), v.trim().to_string()); }
    }
    let get = |k: &str, def: &str| kv.get(k).cloned().unwrap_or_else(|| def.to_string());
    Ok(ImageMeta {
        id: get("id", "unknown"), name: get("name", "Android"), release: get("release", "?"),
        api: get("api", "19").parse().unwrap_or(19), abi: get("abi", "armeabi-v7a"),
        skin: get("skin", "AOSP"), brand: get("brand", ""), model: get("model", ""),
        width: get("width", "480").parse().unwrap_or(480), height: get("height", "800").parse().unwrap_or(800),
        binder_mode: get("binder_mode", "binder32"), bootclasspath: get("bootclasspath", ""),
        source_file: get("source_file", ""),
    })
}

pub fn list_images() -> io::Result<Vec<ImageMeta>> {
    let dir = data_root().join("images");
    if !dir.is_dir() { return Ok(Vec::new()); }
    let mut out = Vec::new();
    for entry in fs::read_dir(dir)? {
        let p = entry?.path().join("meta.kv");
        if p.is_file() { if let Ok(m) = load_meta(&p) { out.push(m); } }
    }
    out.sort_by(|a, b| a.id.cmp(&b.id));
    Ok(out)
}

pub fn delete_image(id: &str) -> io::Result<()> {
    let p = ImagePaths::for_id(id);
    if p.base.exists() { fs::remove_dir_all(&p.base)?; }
    Ok(())
}
