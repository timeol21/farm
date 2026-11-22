# License Plate Detetion RK3568

## System Version
OK3568 Ubuntu22.04

## Install Project
```shell
# 上传压缩文件到 /userdata/workspace/algo_data 目录下并解压
```

## Install Cmake
```shell
tar -zxvf cmake-4.0.0-linux-aarch64.tar.gz
sudo ln -s /userdata/workspace/cmake-4.0.0-linux-aarch64/bin/cmake /usr/local/bin/cmake
```

## Third Libraries
```shell
    sudo apt update
    sudo apt install libudev-dev
    sudo apt install libharfbuzz-dev
    sudo apt install libopencv-dev
    sudo apt install libopencv-contrib-dev
```

## Compile Project
```shell
    rm -rf build
    cmake -S . -B build && cmake --build build
```

## Auto Start
```shell
sudo cp license_plate_detect.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl start license_plate_detect
sudo systemctl enable license_plate_detect
sudo systemctl status license_plate_detect        # 查看状态
```

