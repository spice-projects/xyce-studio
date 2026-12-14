import json
import os
import sys
from dataclasses import dataclass
from pathlib import Path

# the protocol version this client speaks
PROTOCOL_VERSION = 1


@dataclass(frozen=True)
class DiscoveryRecord:

    protocol: int

    endpoint: str

    token: str

    pid: int

    path: Path | None = None


def _config_directory() -> Path:
    # an explicit XDG root wins on every platform
    xdg = os.environ.get("XDG_CONFIG_HOME")
    if xdg:
        return Path(xdg) / "xyce-studio"
    # windows stores the configuration under the roaming profile
    if os.name == "nt":
        appdata = os.environ.get("APPDATA")
        if appdata:
            return Path(appdata) / "xyce-studio"
        profile = os.environ.get("USERPROFILE")
        if profile:
            return Path(profile) / "AppData" / "Roaming" / "xyce-studio"
    # macos keeps application preferences under the home library
    elif sys.platform == "darwin":
        home = os.environ.get("HOME")
        if home:
            return Path(home) / "Library" / "Preferences" / "xyce-studio"
    # posix keeps the configuration under the home dot config
    else:
        home = os.environ.get("HOME")
        if home:
            return Path(home) / ".config" / "xyce-studio"
    # a missing home falls back to the working directory
    return Path.cwd()


def discovery_directory() -> Path:
    # an explicit override wins, which the scenarios use to isolate a launch
    override = os.environ.get("XYCE_STUDIO_IPC_DIR")
    if override:
        return Path(override).expanduser()
    # otherwise follow the directory the app writes into
    return _config_directory() / "ipc"


def _record_sort_key(path: Path) -> tuple[float, int]:
    # the modification time orders the records from oldest to newest
    try:
        modified = path.stat().st_mtime
    except OSError:
        modified = 0.0
    # the numeric pid keeps the order stable when the timestamps tie
    try:
        pid = int(path.stem)
    except ValueError:
        pid = 0
    # hand out the ordering key
    return modified, pid


def list_records(directory: Path | None = None) -> list[DiscoveryRecord]:
    # the directory the client scans
    root = discovery_directory() if directory is None else Path(directory)
    # the records the scan accepted
    records: list[DiscoveryRecord] = []
    # a missing directory holds no running app
    if not root.is_dir():
        return records
    # every record file names one live process, ordered from oldest to newest
    for path in sorted(root.glob("*.json"), key=_record_sort_key):
        # a record the client cannot read is stale
        try:
            document = json.loads(path.read_text(encoding="utf-8"))
            record = DiscoveryRecord(protocol=int(document["protocol"]), endpoint=str(document["endpoint"]), token=str(document["token"]), pid=int(document["pid"]), path=path)
        except (OSError, ValueError, KeyError, TypeError):
            continue
        # a record of another protocol or without an endpoint is ignored
        if record.protocol != PROTOCOL_VERSION or not record.endpoint or not record.token:
            continue
        # keep the record
        records.append(record)
    # hand out the records
    return records
