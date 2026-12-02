@{
    Common = @(
        'README.md'
        'LICENSE.md'
        'logo.jpg'
    )
    Packages = @(
        @{
            Name = 'flr2csv-{build_number}.zip'
            Files = @('{common}', 'flr2csv.exe')
        }
        @{
            Name = 'flr2csv-{build_number}-win32.zip'
            Files = @('{common}', 'flr2csv-win32.exe')
        }
        @{
            Name = 'flr2csv-{build_number}-sse42.zip'
            Files = @('{common}', 'flr2csv-sse42.exe')
        }
        @{
            Name = 'flr2csv-{build_number}-avx2.zip'
            Files = @('{common}', 'flr2csv-avx2.exe')
        }
        @{
            Name = 'flr2csv-{build_number}-upx.zip'
            Files = @('{common}', 'flr2csv-upx.exe')
            Upx = $true
        }
        @{
            Name = 'flr2csv-{build_number}-win32-upx.zip'
            Files = @('{common}', 'flr2csv-win32-upx.exe')
            Upx = $true
        }
        @{
            Name = 'flr2csv-{build_number}-sse42-upx.zip'
            Files = @('{common}', 'flr2csv-sse42-upx.exe')
            Upx = $true
        }
        @{
            Name = 'flr2csv-{build_number}-avx2-upx.zip'
            Files = @('{common}', 'flr2csv-avx2-upx.exe')
            Upx = $true
        }
    )
}
