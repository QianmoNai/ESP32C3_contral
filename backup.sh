#!/bin/bash

# 备份 ESP32-C6 项目脚本
# 创建时间：2026-03-28

# 源目录（当前工作目录）
SOURCE_DIR="/root/project/ESP32-C6-LCD-1.47-Demo/ESP32-C6/test1"

# 获取当前时间戳作为备份文件名
TIMESTAMP=$(date +"%Y%m%d_%H%M%S")

# 备份目录（在同一层级创建 backup 文件夹）
BACKUP_DIR="/root/project/ESP32-C6-LCD-1.47-Demo/ESP32-C6/backups"

# 创建备份目录（如果不存在）
mkdir -p "$BACKUP_DIR"

# 备份文件名
BACKUP_FILE="$BACKUP_DIR/test1_backup_$TIMESTAMP.tar.gz"

echo "开始备份..."
echo "源目录：$SOURCE_DIR"
echo "备份文件：$BACKUP_FILE"

# 排除的目录和文件（可选）
EXCLUDES="--exclude='.git' --exclude='build' --exclude='*.log'"

# 执行压缩备份
tar -czf "$BACKUP_FILE" $EXCLUDES -C "$(dirname "$SOURCE_DIR")" "$(basename "$SOURCE_DIR")"

# 检查备份是否成功
if [ $? -eq 0 ]; then
    echo "✓ 备份成功完成！"
    echo "备份文件大小：$(du -h "$BACKUP_FILE" | cut -f1)"
    echo "备份文件位置：$BACKUP_FILE"
else
    echo "✗ 备份失败！"
    exit 1
fi
