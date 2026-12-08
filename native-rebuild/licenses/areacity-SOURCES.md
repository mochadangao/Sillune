# Weather place data source

The generated `core/weather/weather_city_data.inc` derives from
[xiangyuecn/AreaCity-JsSpider-StatsGov](https://github.com/xiangyuecn/AreaCity-JsSpider-StatsGov),
release `2025.251231.260403` (published 2026-04-03). The upstream MIT license is
reproduced in `areacity-LICENSE.txt`.

The immutable source files are checked before generation:

| File | SHA-256 |
| --- | --- |
| `ok_geo.csv` | `ac2641b1cb137d099779f49b21b965919591af9d82a29a911f6270530fef8ed7` |
| `ok_data_level3.csv` (distributed as `ok3.csv` in the release) | `dd5a1594565b65fa3fea5ce4b9935e0b28908226949ae44f07ebfd533428e8ff` |

From the repository root, regenerate with:

```powershell
node native-rebuild/tools/generate-weather-city-data.mjs --geo path/to/ok_geo.csv --level3 path/to/ok3.csv --output native-rebuild/core/weather/weather_city_data.inc
node native-rebuild/tools/generate-weather-city-data.mjs --geo path/to/ok_geo.csv --level3 path/to/ok3.csv --output native-rebuild/core/weather/weather_city_data.inc --check
```

The generated file currently contains 3,185 places (210,102 bytes, SHA-256
`d69f3523747974353a9a0ea67e523cd54daa98ae24139efcb7f60b49cc22f5eb`).

Only city-level (`deep=1`) and district/county-level (`deep=2`) rows that carry
a centre point are packed. Rows without `geo` are excluded, which currently
removes Taiwan; a county-level city that repeats its own row one level down is
kept once at the city level. The `geo` column is GCJ-02 (`"longitude latitude"`),
and the runtime sends those coordinates to the existing Qweather coordinate
search with the Met.no fallback. The table is compiled into `sillune-core` as a
read-only array; the CSV files are build-time inputs and their contents are
never loaded at runtime.

Search is local and deterministic: exact name, prefix, contains, then context
matches, with city level, name length and adcode as tie-breakers. Place ids are
`cn-<adcode>` and are validated against this table before they reach the
weather session, so a stale id in a settings file falls back to automatic
location instead of selecting an arbitrary coordinate.
