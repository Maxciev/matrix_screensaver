# Matrix Rain

A tiny native Windows screensaver of the falling green code (Win32 + OpenGL, 32 KB, no dependencies).

![Matrix Rain demo](demo.gif)

## Install

1. Download [`MatrixRain.scr`](MatrixRain.scr) and keep it in a permanent folder.
2. Right-click it → **Install**.

The file is unsigned: on the SmartScreen warning, choose **More info → Run anyway**.

## Other files

- [`matrix.html`](matrix.html) — the same engine in a browser (F11 for full screen).
- [`matrix_scr.c`](matrix_scr.c) — the source. Build with MinGW:

```
x86_64-w64-mingw32-gcc -O2 -mwindows -municode matrix_scr.c -o MatrixRain.scr -lopengl32 -lgdi32
```

## License

[MIT](LICENSE)
