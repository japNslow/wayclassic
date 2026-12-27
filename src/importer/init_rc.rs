use std::collections::BTreeMap;
use std::fs;
use std::io;
use std::path::Path;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ServiceSpec {
    pub name: String,
    pub argv: Vec<String>,
    pub disabled: bool,
    pub oneshot: bool,
}

#[derive(Debug, Default)]
pub struct InitPlan {
    pub exports: BTreeMap<String, String>,
    pub services: Vec<ServiceSpec>,
}

pub fn parse_init_rc(text: &str) -> InitPlan {
    let mut plan = InitPlan::default();
    let mut current: Option<ServiceSpec> = None;
    for raw in text.lines() {
        let line = raw.trim();
        if line.is_empty() || line.starts_with('#') { continue; }
        let parts: Vec<&str> = line.split_whitespace().collect();
        if parts.is_empty() { continue; }
        match parts[0] {
            "service" if parts.len() >= 3 => {
                if let Some(s) = current.take() { plan.services.push(s); }
                current = Some(ServiceSpec {
                    name: parts[1].to_string(),
                    argv: parts[2..].iter().map(|s| s.to_string()).collect(),
                    disabled: false,
                    oneshot: false,
                });
            }
            "on" | "import" => {
                if let Some(s) = current.take() { plan.services.push(s); }
            }
            "export" if parts.len() >= 3 => {
                plan.exports.insert(parts[1].to_string(), parts[2..].join(" "));
            }
            "disabled" => { if let Some(s) = current.as_mut() { s.disabled = true; } }
            "oneshot" => { if let Some(s) = current.as_mut() { s.oneshot = true; } }
            _ => {}
        }
    }
    if let Some(s) = current.take() { plan.services.push(s); }
    plan
}

pub fn save_services(path: &Path, services: &[ServiceSpec]) -> io::Result<()> {
    let mut out = String::new();
    for s in services {
        out.push_str(&format!("{}\t{}\t{}\t{}\n", s.name, s.disabled, s.oneshot, s.argv.join(" ")));
    }
    fs::write(path, out)
}

pub fn load_services(path: &Path) -> io::Result<Vec<ServiceSpec>> {
    let txt = fs::read_to_string(path)?;
    let mut out = Vec::new();
    for line in txt.lines() {
        let cols: Vec<&str> = line.split('\t').collect();
        if cols.len() >= 4 {
            out.push(ServiceSpec {
                name: cols[0].into(),
                disabled: cols[1] == "true",
                oneshot: cols[2] == "true",
                argv: cols[3].split_whitespace().map(|s| s.into()).collect(),
            });
        }
    }
    Ok(out)
}
