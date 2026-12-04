# Server

- `core/`: Python core service. It currently contains the **reference protocol
  codec** (`openpawtrack/protocol.py`) and its tests.
- Planned for M1: receiver bridge, SQLite storage, MQTT, Home Assistant
  discovery, and packaging as a Home Assistant add-on.

```
cd core
pip install cryptography pytest
python3 -m pytest
```

License: AGPL-3.0-only
