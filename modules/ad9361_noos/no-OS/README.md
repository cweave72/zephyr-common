# ADI no-OS files

This directory contains unchanged copies of files from the Analog Devices no-OS
repository. Do not edit them. The port is in `../src` and `../include`.

| Item       | Value                                        |
|------------|----------------------------------------------|
| Repository | <https://github.com/analogdevicesinc/no-OS>  |
| Commit     | `88588ae60c0235321549ff9a18dafcd03e6ba6bb`   |
| License    | BSD-3-Clause (`LICENSE_BSD`)                 |

| Directory | Source directory in no-OS           |
|-----------|-------------------------------------|
| `ad9361`  | `drivers/rf-transceiver/ad9361`     |
| `include` | `include`                           |
| `util`    | `util`                              |

To update the files:

1. Copy each file again from the new commit.
2. Change the commit in this file.
3. Run the test in `tests/ad9361_noos`.
