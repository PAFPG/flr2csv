# flr2csv

![flr2csv](logo.jpg)

`flr2csv` converts Amiga FLR database files (produced by very popular database program in Poland, called MiAmigaFile III) to CSV on Windows and Linux. It reads the database title, field definitions and records, converts Amiga text to UTF-8, and writes properly quoted CSV output.

![Language: C](https://img.shields.io/badge/C-00599C?style=flat-square&logo=c&logoColor=white) [![License: MIT](https://img.shields.io/badge/License-MIT-2E7D32?style=flat-square)](LICENSE.md) [![Windows binaries, Linux source](https://img.shields.io/badge/Windows%20binaries%20%7C%20Linux%20source-555555?style=flat-square)](docs/BUILD.md)

## Features

- Read FLR field definitions and records and export them as quoted UTF-8 CSV.
- Optionally sort records by a selected column before exporting.

## Usage

```text
flr2csv [switches] input.flr [output.csv]
```

> [!TIP]
> Omit the output path to create the `.csv` file next to the input FLR file.

Examples:

```powershell
.\flr2csv.exe database.flr
.\flr2csv.exe database.flr database.csv
.\flr2csv.exe --sort-by-col-idx 2 database.flr
.\flr2csv.exe --help
.\flr2csv.exe --version
```

## Screenshots

![flr2csv command-line help](docs/screenshots/flr2csv.webp)

*&#128247; Command-line help*

## Notes

Prebuilt release packages are for Windows. On Linux, run the source build as
`./build/linux/flr2csv input.flr output.csv`.

## References

- [Build and test guide](docs/BUILD.md) for Windows and Linux.

## Credits & AI Disclosure

[![Polish Amiga Floppy Preservation Group](docs/userbar-blue.png)](https://www.pafpg.pl)

Created with AI assistance by ZeeWolf of Polish Amiga Floppy Preservation Group
in 2026. Reviewed and tested by ZeeWolf.

## License

This project is licensed under the MIT License. See [LICENSE.md](LICENSE.md) for the full text.
