# new-dash: dashboard prototypes (not part of the firmware build)

- `proto1/` first prototype (index.html, DESIGN.md, fixtures.json, server.mjs)
- `proto2/` second prototype (newer, bigger index.html + DESIGN.md)
- `v2/` dashboard v2: the pixel room page (`/dash`), see v2/DASHBOARD.md
- `v3/` dashboard v3 prototype (the base of the current main page), run: `node new-dash/v3/server.mjs 3200`, open `/?dev=mock-full`
- `screenshots/` screenshots of all of the above (made with mock data)

Run: `node new-dash/proto2/server.mjs <device-ip> 3101` then open http://localhost:3101 (serves index.html, proxies the device API;
fixtures.json is used when the device does not answer). Design notes in each DESIGN.md.
Originals were developed in ~/xzg_development/dashboard-proto{,2}.
