# Project Ideas for the C64

1. **C64-MD**: Full-screen Markdown editor with 16MB REU support
2. **Retro Sync**: TCP/IP file server over VICE SwiftLink RS-232
3. **Future Idea**: Split-screen PETSCII Markdown previewer!

| Component | Address | Notes |
| --- | --- | --- |
| VIC-II Screen | `$0400` | 40x25 Text Matrix |
| Custom Font | `$3000` | 2KB Markdown RAM Font |
| SwiftLink ACIA | `$DE00` | 38,400 bps over IP232 |
| 16MB REU DMA | `$DF00` | 4,096 lines x 256 bytes |
