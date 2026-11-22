#!/usr/bin/env python3
import argparse
import shutil
from pathlib import Path

HERE = Path(__file__).resolve().parent
OVERLAY = HERE / 'overlay'
GUID = '{ 0xAC, 0xC4, 0x34, 0x86, 0x2D, 0x43, 0x57, 0x4D, 0x97, 0x14, 0x6C, 0x02, 0xD4, 0xF5, 0xD9, 0xBD }'


def once(text, old, new, name):
    if text.count(old) != 1:
        raise SystemExit(f'apply-overlay: {name}: expected exactly one {old[:60]!r}')
    return text.replace(old, new, 1)


def edit(path, change):
    text = path.read_text()
    path.write_text(change(text))


def main():
    parser = argparse.ArgumentParser(description='Put the HackIOS menu and branding into a Mu-Silicium tree for the Pad 5.')
    parser.add_argument('mu', type=Path, nargs='?', default=HERE / 'mu')
    args = parser.parse_args()
    mu = args.mu.resolve()
    pkg = mu / 'Platforms/Xiaomi/nabuPkg'
    menu = pkg / 'Applications/DarwinMenu'
    if (menu / 'DarwinMenu.inf').exists():
        raise SystemExit('apply-overlay: already applied')
    menu.mkdir(parents=True)
    for source in (OVERLAY / 'DarwinMenu').iterdir():
        shutil.copyfile(source, menu / source.name)

    def darwin_menu(text):
        text = once(text, '"Boot iOS (USB loader)"', '"Boot iPadOS (USB loader)"', 'DarwinMenu.c')
        text = once(text, '''  DrawHackIOS (Selected);
  Status = StartEmbedded (ImageHandle, &LoaderGuid);
  if (EFI_ERROR (Status)) {
    DiagnosticScreenStart ();
    DiagnosticLine ("HackIOS UEFI: automatic USB loader returned %r", Status);
  }
''', '', 'DarwinMenu.c')
        return once(text, 'HackIOS UEFI -- OnePlus Ace 6T', 'HackIOS UEFI -- Xiaomi Pad 5', 'DarwinMenu.c')
    edit(menu / 'DarwinMenu.c', darwin_menu)

    def ui(text):
        text = once(text, '"Boot iOS","Diagnostics"', '"Boot iPadOS","Diagnostics"', 'HackIOSUi.h')
        text = once(text, '"Return to your phone"', '"Return to Android"', 'HackIOSUi.h')
        return once(text, '"ONEPLUS ACE 6T"', '"XIAOMI PAD 5"', 'HackIOSUi.h')
    edit(menu / 'HackIOSUi.h', ui)
    edit(menu / 'DarwinPreflight.c', lambda t: once(t, 'for the Ace 6T port.', 'for the Pad 5 port.', 'DarwinPreflight.c'))

    def dsc(text):
        text = once(text, '[PcdsFixedAtBuild]\n', '[BuildOptions]\n  *_*_*_CC_FLAGS = -DHACKIOS_PROJECT=1\n\n[PcdsFixedAtBuild]\n'
                    f'  gEfiMdeModulePkgTokenSpaceGuid.PcdBootManagerMenuFile|{GUID}\n', 'nabu.dsc')
        return once(text, '[Components]\n', '[Components]\n  nabuPkg/Applications/DarwinMenu/DarwinMenu.inf\n', 'nabu.dsc')
    edit(pkg / 'nabu.dsc', dsc)
    edit(pkg / 'nabu.fdf', lambda t: once(t, '  # SmBios\n', '  INF nabuPkg/Applications/DarwinMenu/DarwinMenu.inf\n\n  # SmBios\n', 'nabu.fdf'))

    library = mu / 'Silicon/Silicium/SiliciumPkg/Library'

    def options(text):
        text = once(text, 'STATIC\nUINTN\nRegisterFvBootOption', '#if !defined(HACKIOS_PROJECT)\nSTATIC\nUINTN\nRegisterFvBootOption', 'MsBootOptionsLib.c')
        text = once(text, '\nVOID\nEFIAPI\nMsBootOptionsLibRegisterDefaultBootOptions', '\n#endif\n\nVOID\nEFIAPI\nMsBootOptionsLibRegisterDefaultBootOptions', 'MsBootOptionsLib.c')
        text = once(text, 'MsBootOptionsLibRegisterDefaultBootOptions ()\n{\n', 'MsBootOptionsLibRegisterDefaultBootOptions ()\n{\n#if defined(HACKIOS_PROJECT)\n  return;\n#else\n', 'MsBootOptionsLib.c')
        return once(text, '\n}\n\nEFI_BOOT_MANAGER_LOAD_OPTION*\nEFIAPI\nMsBootOptionsLibGetDefaultOptions', '\n#endif\n}\n\nEFI_BOOT_MANAGER_LOAD_OPTION*\nEFIAPI\nMsBootOptionsLibGetDefaultOptions', 'MsBootOptionsLib.c')
    edit(library / 'MsBootOptionsLib/MsBootOptionsLib.c', options)
    edit(library / 'BootManagerLib/BootManager.c', lambda t: once(t, '  BootManagerFlag = EnterBootManager ();',
         '#if defined(HACKIOS_PROJECT)\n  BootManagerFlag = TRUE;\n#else\n  BootManagerFlag = EnterBootManager ();\n#endif', 'BootManager.c'))
    shutil.copyfile(OVERLAY / 'BootLogo.bmp', mu / 'Silicon/Silicium/SiliciumPkg/Include/Resources/BootLogo.bmp')
    print('apply-overlay: the HackIOS menu and branding are in', mu)


if __name__ == '__main__':
    main()
