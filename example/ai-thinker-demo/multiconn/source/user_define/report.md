# BLE GATT Service Report

| Property       | Value                          |
|----------------|--------------------------------|
| **Timestamp**  | 2026-06-22T16:02:43.501+0800 |
| **Device**     | ai-thinker |
| **MAC Address**| `84:89:15:64:84:12` |
| **Services**   | 5 |
| **Characteristics** | 17 |
| **Descriptors**     | 3 |

---

## Table of Contents

1. [Generic Access](#service-1)
2. [Generic Attribute](#service-2)
3. [Device Information](#service-3)
4. [Unknown Vendor UUID](#service-4)
5. [Unknown Vendor UUID](#service-5)

---

## Service 1: Generic Access {#service-1}

| Property         | Value |
|------------------|-------|
| **UUID**         | `00001800-0000-1000-8000-00805f9b34fb` |
| **Name**         | Generic Access |
| **Characteristics** | 3 |

### Characteristics

| # | UUID | Name | Properties | Value (Hex) | Value (ASCII) | Descriptors |
|---|------|------|------------|-------------|---------------|-------------|
| 1 | `00002a00-0000-1000-8000-00805f9b34fb` | Device Name | Read | `61 69 2D 74 68 69 6E 6B 65 72` | `ai-thinker` | 0 |
| 2 | `00002a01-0000-1000-8000-00805f9b34fb` | Appearance | Read | `00 00` | `..` | 0 |
| 3 | `00002a04-0000-1000-8000-00805f9b34fb` | Peripheral Preferred Connection Parameters | Read | `0F 00 0F 00 00 00 E8 03` | `........` | 0 |

[Back to TOC ▲](#table-of-contents)

---

## Service 2: Generic Attribute {#service-2}

| Property         | Value |
|------------------|-------|
| **UUID**         | `00001801-0000-1000-8000-00805f9b34fb` |
| **Name**         | Generic Attribute |
| **Characteristics** | 1 |

### Characteristics

| # | UUID | Name | Properties | Value (Hex) | Value (ASCII) | Descriptors |
|---|------|------|------------|-------------|---------------|-------------|
| 1 | `00002a05-0000-1000-8000-00805f9b34fb` | Service Changed | Indicate | `[empty]` | - | 1 |

### Descriptors

**Characteristic 1:** Service Changed

| # | UUID | Name | Value (Hex) |
|---|------|------|-------------|
| 1 | `00002902-0000-1000-8000-00805f9b34fb` | Client Characteristic Configuration | `02 00` |

[Back to TOC ▲](#table-of-contents)

---

## Service 3: Device Information {#service-3}

| Property         | Value |
|------------------|-------|
| **UUID**         | `0000180a-0000-1000-8000-00805f9b34fb` |
| **Name**         | Device Information |
| **Characteristics** | 9 |

### Characteristics

| # | UUID | Name | Properties | Value (Hex) | Value (ASCII) | Descriptors |
|---|------|------|------------|-------------|---------------|-------------|
| 1 | `00002a23-0000-1000-8000-00805f9b34fb` | System ID | Read | `12 84 64 00 00 15 89 84` | `..d.....` | 0 |
| 2 | `00002a24-0000-1000-8000-00805f9b34fb` | Model Number String | Read | `4D 6F 64 65 6C 20 4E 75 6D 62 65 72` | `Model Number` | 0 |
| 3 | `00002a25-0000-1000-8000-00805f9b34fb` | Serial Number String | Read | `53 65 72 69 61 6C 20 4E 75 6D 62 65 72` | `Serial Number` | 0 |
| 4 | `00002a26-0000-1000-8000-00805f9b34fb` | Firmware Revision String | Read | `46 69 72 6D 77 61 72 65 20 52 65 76 69 73 69 6F 6E` | `Firmware Revision` | 0 |
| 5 | `00002a27-0000-1000-8000-00805f9b34fb` | Hardware Revision String | Read | `48 61 72 64 77 61 72 65 20 52 65 76 69 73 69 6F 6E` | `Hardware Revision` | 0 |
| 6 | `00002a28-0000-1000-8000-00805f9b34fb` | Software Revision String | Read | `53 6F 66 74 77 61 72 65 20 52 65 76 69 73 69 6F 6E` | `Software Revision` | 0 |
| 7 | `00002a29-0000-1000-8000-00805f9b34fb` | Manufacturer Name String | Read | `4D 61 6E 75 66 61 63 74 75 72 65 72 20 4E 61 6D 65` | `Manufacturer Name` | 0 |
| 8 | `00002a2a-0000-1000-8000-00805f9b34fb` | IEEE 11073-20601 Regulatory Cert Data | Read | `FE 00 65 78 70 65 72 69 6D 65 6E 74 61 6C` | `..experimental` | 0 |
| 9 | `00002a50-0000-1000-8000-00805f9b34fb` | PnP ID | Read | `01 04 05 00 00 10 01` | `.......` | 0 |

[Back to TOC ▲](#table-of-contents)

---

## Service 4: Unknown Vendor UUID {#service-4}

| Property         | Value |
|------------------|-------|
| **UUID**         | `5833ff01-9b8b-5191-6142-22a4536ef123` |
| **Name**         | Unknown Vendor UUID |
| **Characteristics** | 2 |

### Characteristics

| # | UUID | Name | Properties | Value (Hex) | Value (ASCII) | Descriptors |
|---|------|------|------------|-------------|---------------|-------------|
| 1 | `5833ff02-9b8b-5191-6142-22a4536ef123` | Unknown Vendor UUID | Write | `[empty]` | - | 0 |
| 2 | `5833ff03-9b8b-5191-6142-22a4536ef123` | Unknown Vendor UUID | Notify | `[empty]` | - | 1 |

### Descriptors

**Characteristic 2:** Unknown Vendor UUID

| # | UUID | Name | Value (Hex) |
|---|------|------|-------------|
| 1 | `00002902-0000-1000-8000-00805f9b34fb` | Client Characteristic Configuration | `00 00` |

[Back to TOC ▲](#table-of-contents)

---

## Service 5: Unknown Vendor UUID {#service-5}

| Property         | Value |
|------------------|-------|
| **UUID**         | `55535343-fe7d-4ae5-8fa9-9fafd205e455` |
| **Name**         | Unknown Vendor UUID |
| **Characteristics** | 2 |

### Characteristics

| # | UUID | Name | Properties | Value (Hex) | Value (ASCII) | Descriptors |
|---|------|------|------------|-------------|---------------|-------------|
| 1 | `49535343-8841-43f4-a8d4-ecbe34729bb3` | Unknown Vendor UUID | WriteWithoutResp, Write | `[empty]` | - | 0 |
| 2 | `49535343-1e4d-4bd9-ba61-23c647249616` | Unknown Vendor UUID | Read, Notify | `[empty]` | - | 1 |

### Descriptors

**Characteristic 2:** Unknown Vendor UUID

| # | UUID | Name | Value (Hex) |
|---|------|------|-------------|
| 1 | `00002902-0000-1000-8000-00805f9b34fb` | Client Characteristic Configuration | `00 00` |

[Back to TOC ▲](#table-of-contents)

---

## Summary

```
Device     : ai-thinker
MAC        : 84:89:15:64:84:12
Services   : 5
Chars      : 17
Descriptors: 3
```

*Generated by ble_get_gatt_ser v1.0.0*
