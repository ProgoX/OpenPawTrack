# Server

`core/` is the Python core service (package `openpawtrack`):

| Module | Job |
|---|---|
| `protocol.py` | reference codec of the radio protocol |
| `receiver.py` | RAK3172 with stock RUI3 AT firmware (P2P receive), and a simulator |
| `core.py` | decrypt, replay check, store, animal/device state |
| `hotswap.py` | which tracker is on the animal (decision D-04) |
| `db.py` | SQLite |
| `mqtt.py` | MQTT + Home Assistant discovery |
| `web.py`, `static/` | web UI and JSON API |
| `ha_addon.py` | entry point inside the Home Assistant add-on |

`ha-addon/openpawtrack/` is the Home Assistant add-on. The repository root
holds `repository.yaml`, so you can add this GitHub repository as an add-on
repository.

## Run without Home Assistant

```
cd core
pip install .
echo '{"serial_port": "sim", "mqtt": {"enabled": false}}' > config.json
openpawtrack -c config.json run          # web UI on http://localhost:8099/
```

Use `"serial_port": "/dev/ttyUSB0"` for a real receiver. Manage trackers from
the command line with `openpawtrack -c config.json device add <id> --name A --animal Minka`.

## Tests

```
cd core
pip install -r requirements-dev.txt
python -m pytest
```

License: AGPL-3.0-only. Bundled Leaflet (`static/leaflet/`): BSD-2-Clause.
