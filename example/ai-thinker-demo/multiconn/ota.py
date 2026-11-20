#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ota.py —— PB-03 UART Xmodem OTA 一体化工具（hex 打包 + 串口升级）

合并原 build_ota.py / uart_ota.py，波特率全部可配。

用法:
  python ota.py build <app.hex> [-o out.bin]
  python ota.py send  <ota.bin> -p COM5 [--at-baud 1000000] [--data-baud 500000] [--delay-ms 0]
  python ota.py flash <app.hex> -p COM5 [-o out.bin] [--at-baud ...] [--data-baud ...] [--delay-ms ...]

波特率说明:
  --at-baud    发送 AT+UARTOTA 命令用的波特率，必须与固件 USER_AT_UART_BAUD 一致
               （本工程当前为 1000000，见 source/user_define/user_serial.h）
  --data-baud  Xmodem 数据段波特率，必须与固件 USER_XMODEM_DATA_BAUD 一致
               （本工程当前为 500000，见 source/user_define/user_xmodem.c）
               500000 快路径要求 USER_XMODEM_PAUSE_RADIO=1；115200 为兜底路径。

依赖:
  build 仅用标准库；send/flash 需要 pyserial 与 xmodem:
      pip install pyserial xmodem
"""
import argparse
import os
import sys
import time

# --- OTA 镜像打包参数（与原 build_ota.py 保持一致） ---
MAX_PART  = 0x4000     # 每段 16KB（SLB_PBUF_SIZE 上限内）
DATA_BASE = 0x1000     # 交换区数据区基址

# --- 串口默认波特率（与固件宏一致） ---
DEFAULT_AT_BAUD   = 1000000
DEFAULT_DATA_BAUD = 500000

HANDSHAKE_TIMEOUT = 18.0


# ===========================================================================
# 镜像打包
# ===========================================================================

def crc16(a, data):    # 与 ooo_bin.py / SLBoot 相同：多项式 0xA001，初值 0
    for byte in data:
        a ^= byte
        for _ in range(8):
            if a & 1:
                a = (a >> 1) ^ 0xA001
            else:
                a >>= 1
    return a & 0xFFFF


def hexf(hexfile):      # 解析 intel hex -> 按 64KB 上址分隔的 [run_addr, bytes] 段
    table, result, addr, addr_flg = [], b'', 0, 0
    with open(hexfile, 'r') as f:
        for raw in f:
            line = raw.strip()
            if not line.startswith(':'):
                continue
            size = int(line[1:3], 16)
            typ  = int(line[7:9], 16)
            if typ == 4:                       # 扩展地址(高16位)
                if result:
                    table.append([addr, result])
                addr, addr_flg, result = int(line[9:13], 16) << 16, 0, b''
                continue
            if typ in (5, 1):                  # 起始地址 / EOF
                if result:
                    table.append([addr, result])
                break
            if typ != 0:
                continue
            if addr_flg == 0:
                addr_flg = 1
                addr |= int(line[3:7], 16)
            result += bytes.fromhex(line[9:9 + size * 2])
    return table


def pack_exchange(segments):
    """ooo_bin.py 等价打包：输出交换区镜像字节(分区表在 0x10 起,数据在 0x1000 起)"""
    total = DATA_BASE + sum((len(d) + 3) & ~3 for _, d in segments) + 0x10 * (len(segments) + 1)
    buf = bytearray([0xff]) * total
    parts, faddr = [], 0
    # partition 0: SOIF 特殊信息区(256B)，run=0xffff00f0
    soif = b'\xff' * 256
    parts.append([faddr, 0xffff00f0, 256, crc16(0, soif)])
    buf[DATA_BASE + faddr: DATA_BASE + faddr + 256] = soif
    faddr += 0x100
    for run, data in segments:
        buf[DATA_BASE + faddr: DATA_BASE + faddr + len(data)] = data
        parts.append([faddr, run, len(data), crc16(0, data)])
        faddr += (len(data) + 3) & 0xfffffffc
    end = DATA_BASE + faddr
    # 分区数
    buf[4:8] = len(parts).to_bytes(4, 'little')
    for i, (fa, ru, sz, cr) in enumerate(parts):       # 分区记录: faddr,run,size,crc
        o = 0x10 + i * 16
        for j, v in enumerate((fa, ru, sz, cr)):
            buf[o + j * 4: o + j * 4 + 4] = v.to_bytes(4, 'little')
    return bytes(buf[:end])


def split_exchange(b):
    """split_slb_img.py 等价切包：>16KB 分区切成连续子分区"""
    n = int.from_bytes(b[4:8], 'little')
    recs = []
    for i in range(n):
        o = 0x10 + i * 16
        recs.append(tuple(int.from_bytes(b[o + k: o + k + 4], 'little') for k in (0, 4, 8, 12)))
    new = []
    for faddr, run, size, crc in recs:
        if size <= MAX_PART:
            new.append([faddr, run, size, crc])
            continue
        off = 0
        while off < size:
            seg = min(MAX_PART, size - off)
            data = b[DATA_BASE + faddr + off: DATA_BASE + faddr + off + seg]
            new.append([faddr + off, run + off, seg, crc16(0, data)])
            off += seg
    buf = bytearray(b[:DATA_BASE])
    buf[4:8] = len(new).to_bytes(4, 'little')
    for i, (fa, ru, sz, cr) in enumerate(new):
        o = 0x10 + i * 16
        for j, v in enumerate((fa, ru, sz, cr)):
            buf[o + j * 4: o + j * 4 + 4] = v.to_bytes(4, 'little')
    for o in range(0x10 + len(new) * 16, DATA_BASE):
        buf[o] = 0xff
    return bytes(buf) + b[DATA_BASE:], new


def build_image(hex_path, out_path=None):
    """把 Keil 生成的 .hex 打包成 OTA .bin，返回输出路径。"""
    hex_path = os.path.abspath(hex_path)
    if not os.path.isfile(hex_path):
        raise FileNotFoundError('找不到文件: %s' % hex_path)

    if out_path is None:
        base = hex_path[:-4] if hex_path.lower().endswith('.hex') else hex_path
        out_path = base + '_ota.bin'
    out_path = os.path.abspath(out_path)

    segs = hexf(hex_path)
    if not segs:
        raise ValueError('hex 中没有可用的数据段: %s' % hex_path)

    print('[1/3] 解析 hex: %d 个代码段' % len(segs))
    for run, d in segs:
        print('        run=0x%08x size=%d (0x%x)' % (run, len(d), len(d)))

    img = pack_exchange(segs)
    print('[2/3] 打包交换区镜像: %d B (0x%x)' % (len(img), len(img)))

    final, new_parts = split_exchange(img)
    print('[3/3] 16KB 切包: %d 个分区 -> %d 个分区, 最大 0x%x'
          % (int.from_bytes(img[4:8], 'little'), len(new_parts),
             max(p[2] for p in new_parts)))

    with open(out_path, 'wb') as f:
        f.write(final)

    print('---')
    print('最终镜像: %s (%d B, 0x%x)' % (out_path, len(final), len(final)))
    print('发送命令: python ota.py send "%s" -p COM5' % out_path)
    return out_path


# ===========================================================================
# 串口发送（Xmodem 1K）
# ===========================================================================

def send_image(bin_path, port, at_baud, data_baud, delay_ms):
    """通过串口把 OTA 镜像发给设备，返回进程退出码。"""
    try:
        import serial
        from xmodem import XMODEM
    except ImportError as exc:
        print('缺少 Python 依赖: %s' % exc)
        print('请先安装: pip install pyserial xmodem')
        return 1

    bin_path = os.path.abspath(bin_path)
    if not os.path.isfile(bin_path):
        print('找不到文件:', bin_path)
        return 1

    with open(bin_path, 'rb') as f:
        fw = f.read()

    delay = delay_ms / 1000.0

    try:
        ser = serial.Serial(port, at_baud, timeout=1)
    except serial.SerialException as exc:
        print('打开串口 %s 失败: %s' % (port, exc))
        return 1

    def getc(n=1, wt=1):
        ser.timeout = wt if wt else 1
        d = ser.read(n)
        return d if d else None

    def putc(d, t=0):
        n = ser.write(d)
        if delay > 0:
            time.sleep(delay)      # 发送每块后主动让出，避免长帧+擦除边界丢帧
        return n

    try:
        ser.reset_input_buffer()

        # 1) 发送 AT 进入命令(AT+UARTOTA)。命令在 AT 波特率(at_baud)下发
        cmd = b'AT+UARTOTA\r\n'
        print('[1] 发送命令(AT@%d): %r  (固件 %d B, 块间延时=%dms, 数据波特率=%d)'
              % (at_baud, cmd.decode(), len(fw), delay_ms, data_baud))
        ser.write(cmd)

        # 等设备把 at_baud 下的回执(+OTA:START/OK)排空后，切到数据波特率。
        # data_baud == at_baud 时为空切换。
        time.sleep(0.2)
        if data_baud != at_baud:
            ser.baudrate = data_baud
            print('    数据段波特率切换 -> %d' % data_baud)
        ser.reset_input_buffer()

        # 2) 握手探测 (data_baud)
        print('[2] 等待设备握手字符 C(0x43) @%d ...' % data_baud)
        t0 = time.time()
        got = b''
        while time.time() - t0 < HANDSHAKE_TIMEOUT:
            b = ser.read(1)
            if not b:
                continue
            got += b
            if b == b'C':
                print('    -> 第 %.1fs 收到握手字符 C，开始传输' % (time.time() - t0))
                break
        else:
            print('    -> 未收到握手字符！ 期间收到(hex):', got[:48].hex() or '(空)')
            print('    检查: 接线(P9/P10 AT UART, TX<->RX交叉,共地) / 设备是否进接收态')
            print('          / --at-baud 是否与固件 USER_AT_UART_BAUD 一致')
            print('          / --data-baud 是否与固件 USER_XMODEM_DATA_BAUD 一致')
            return 1

        # 3) 传输（打印进度）
        print('[3] 传输中 ...')

        def prog(total, success, error):
            if success and success % 10 == 0:
                print('    已确认 %d 块' % success)

        ok = XMODEM(getc, putc, mode='xmodem1k').send(
            __import__('io').BytesIO(fw), retry=25, timeout=5, callback=prog)
        print('传输成功' if ok else '传输失败（见上方提示）')
        return 0 if ok else 1
    finally:
        ser.close()


# ===========================================================================
# CLI
# ===========================================================================

def _add_send_options(sp):
    sp.add_argument('-p', '--port', required=True,
                    help='串口，例如 COM5 或 /dev/ttyUSB0')
    sp.add_argument('--at-baud', type=int, default=DEFAULT_AT_BAUD,
                    help='AT 命令波特率，须与固件 USER_AT_UART_BAUD 一致（默认 %(default)s）')
    sp.add_argument('--data-baud', type=int, default=DEFAULT_DATA_BAUD,
                    help='Xmodem 数据段波特率，须与固件 USER_XMODEM_DATA_BAUD 一致（默认 %(default)s）')
    sp.add_argument('--delay-ms', type=float, default=0.0,
                    help='每块发送后的额外延时 ms（默认 %(default)s）')


def main(argv=None):
    parser = argparse.ArgumentParser(
        prog='ota.py',
        description='PB-03 UART Xmodem OTA 工具：hex 打包 + 串口升级',
        formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='cmd')

    pb = sub.add_parser('build', help='把 Keil 生成的 .hex 打包成可升级的 OTA bin')
    pb.add_argument('hex', help='输入 .hex 文件')
    pb.add_argument('-o', '--output', help='输出 .bin（默认 <hex>_ota.bin）')

    ps = sub.add_parser('send', help='通过串口发送已打包的 OTA bin')
    ps.add_argument('bin', help='OTA .bin 文件')
    _add_send_options(ps)

    pf = sub.add_parser('flash', help='打包并立即发送（build + send）')
    pf.add_argument('hex', help='输入 .hex 文件')
    pf.add_argument('-o', '--output', help='输出 .bin（默认 <hex>_ota.bin）')
    _add_send_options(pf)

    args = parser.parse_args(argv)
    if not args.cmd:
        parser.print_help()
        return 2

    if args.cmd == 'build':
        try:
            build_image(args.hex, args.output)
        except (FileNotFoundError, ValueError) as exc:
            print('错误:', exc)
            return 1
        return 0

    if args.cmd == 'send':
        return send_image(args.bin, args.port, args.at_baud,
                          args.data_baud, args.delay_ms)

    # flash
    try:
        out = build_image(args.hex, args.output)
    except (FileNotFoundError, ValueError) as exc:
        print('错误:', exc)
        return 1
    print()
    return send_image(out, args.port, args.at_baud, args.data_baud, args.delay_ms)


if __name__ == '__main__':
    sys.exit(main())
