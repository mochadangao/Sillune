# Sillune island navigation assets

`sillune-mark-white.svg` is Sillune's own split-arc ring mark, the same shape as
`packaging/sillune.ico` with the dark tile, glow and excess framing removed. Its
transparent white PNG is rendered at 256 × 256 for native navigation.

`tool-clipboard.svg` and `tool-files.svg` are Sillune's clipboard and file-staging
navigation drawings. Their PNGs are rendered at 128 × 128; inactive variants
retain the same artwork with reduced alpha. No external project assets are used.

Regenerate the PNGs with `tools/render-island-tool-icons.mjs` and an installed
`sharp` module (`SILLUNE_SHARP_MODULE` may point to its module directory).
`island_assets.rc` embeds the five PNGs used by the native navigation.
