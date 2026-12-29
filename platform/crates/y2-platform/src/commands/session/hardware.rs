//! `/run/y2/hardware/`: links with stable names to this player's own devices, so a program names
//! none of its chips (Y2Reborn #260). The Y2 and the Y1 (docs/planning/Y1-REBORN-PLAN.md §18) are
//! looked up side by side: each has its own drivers, and a name without a device has no link.
//! docs/developer/PROGRAMS.md lists them.
// SPDX-License-Identifier: GPL-2.0-only
use crate::{commands::service::radiofw::Reviewed, reply::Failure};
use std::{
    fs,
    os::unix::fs::symlink,
    path::{Path, PathBuf},
};
use y2p_core::Root;

const LINKS: &str = "/run/y2/hardware";
/// Input devices by the name their driver gives them.
const INPUTS: [(&str, &str); 2] = [
    ("headphone-switch", "Y2Audio Headphone"),
    ("vibration", "regulator-haptic"),
];
/// The Y2's DAC (I2C address 0x30) sits on bus 0 or 1, by probe order; the Y1's codec is in its PMIC
/// and needs no hold.
const SOUND: [(&str, &str); 3] = [
    ("headphone-state", "/sys/bus/i2c/devices/*-0030/y2_hp/jack"),
    (
        "headphone-state",
        "/sys/bus/platform/drivers/y1-mt6323-codec/*/jack",
    ),
    ("dac-hold", "/sys/bus/i2c/devices/*-0030/y2_hp/hold"),
];
const FM: &str = "/sys/devices/platform/18070000.connectivity/fm";
/// What the tuner needs from the owner's stock firmware: these links are there before the files.
const FM_FIRMWARE: [(&str, &str); 2] = [
    ("fm-firmware-patch", "mt6627_fm_v1_patch.bin"),
    ("fm-firmware-coeff", "mt6627_fm_v1_coeff.bin"),
];

fn input(root: &Root, driver: &str) -> Option<PathBuf> {
    let named = |event: &PathBuf| {
        fs::read_to_string(event.join("device/name")).is_ok_and(|name| name.trim() == driver)
    };
    let event = root
        .glob("/sys/class/input/event*")
        .into_iter()
        .find(named)?;
    Some(root.path("/dev/input").join(event.file_name()?))
}

/// Make the links afresh; one that cannot be made is a device the program does not have.
pub fn publish(root: &Root) -> Result<(), Failure> {
    let links = root.path(LINKS);
    if links.is_dir() {
        fs::remove_dir_all(&links)?;
    }
    fs::create_dir_all(&links)?;
    let link = |name: &str, target: &Path| symlink(target, links.join(name));
    for (name, driver) in INPUTS {
        if let Some(device) = input(root, driver) {
            link(name, &device)?;
        }
    }
    for (name, pattern) in SOUND {
        if let Some(path) = root.glob(pattern).first() {
            link(name, path)?;
        }
    }
    let tuner = root.path(FM);
    if tuner.is_dir() {
        // Where this player's kernel reads its radio firmware and `radiofw` puts the owner's.
        let firmware = Reviewed::of(root).map_err(|error| Failure::value(error.text()))?;
        let firmware = root.path(&firmware.target);
        link("fm", &tuner)?;
        for (name, file) in FM_FIRMWARE {
            link(name, &firmware.join(file))?;
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::testing::Fixture;

    #[test]
    fn links_name_what_this_player_has_and_nothing_else() {
        let fixture = Fixture::new();
        fixture
            .put("/sys/class/input/event2/device/name", "regulator-haptic\n")
            .put("/sys/class/input/event5/device/name", "mt6582-keypad\n")
            .put("/sys/bus/i2c/devices/0-0050/y2_hp/hold", "0\n")
            .put("/sys/bus/i2c/devices/1-0030/y2_hp/hold", "1\n");
        // Twice: a session that starts again finds its own links.
        for _ in 0..2 {
            publish(&fixture.root).ok().unwrap();
        }
        let links = fixture.path(LINKS);
        let mut names: Vec<_> = fs::read_dir(&links)
            .unwrap()
            .map(|e| e.unwrap().file_name().into_string().unwrap())
            .collect();
        names.sort();
        assert_eq!(names, ["dac-hold", "vibration"]);
        assert_eq!(fs::read_to_string(links.join("dac-hold")).unwrap(), "1\n");
        assert_eq!(
            fs::read_link(links.join("vibration")).unwrap(),
            fixture.path("/dev/input/event2")
        );
        // The tuner's firmware is named before the owner has brought it.
        fixture.put(&format!("{FM}/power"), "0\n");
        publish(&fixture.root).ok().unwrap();
        assert!(links.join("fm/power").exists());
        assert!(fs::symlink_metadata(links.join("fm-firmware-patch")).is_ok());
        assert!(!links.join("fm-firmware-patch").exists());
    }

    #[test]
    fn the_y1_has_its_own_jack_state_and_firmware_folder() {
        let fixture = Fixture::new();
        let codec = "/sys/bus/platform/drivers/y1-mt6323-codec/mt6323-codec/jack";
        let set = include_str!(
            "../../../../../../initramfs/y1-bluetooth/etc/y2linux/radio-firmware.json"
        );
        fixture
            .put("/sys/class/input/event3/device/name", "Y2Audio Headphone\n")
            .put(codec, "state=0\n")
            .put(&format!("{FM}/power"), "0\n")
            .put("/etc/y2linux/radio-firmware.json", set);
        publish(&fixture.root).ok().unwrap();
        let target = |name: &str| fs::read_link(fixture.path(LINKS).join(name)).ok();
        assert_eq!(target("headphone-state"), Some(fixture.path(codec)));
        assert_eq!(
            target("headphone-switch"),
            Some(fixture.path("/dev/input/event3"))
        );
        assert_eq!(
            target("fm-firmware-coeff"),
            Some(fixture.path("/data/firmware/mt6572/mt6627_fm_v1_coeff.bin"))
        );
        assert_eq!(target("dac-hold"), None);
        assert_eq!(target("vibration"), None);
    }
}
