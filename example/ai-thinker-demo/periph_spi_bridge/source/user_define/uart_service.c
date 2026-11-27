/**************************************************************************************************
    @file     uart_service.c
    @brief    BLE UART-like Vendor Service implementation (Service 5).

              Implements the GATT attribute table, read/write callbacks, CCCD
              management, and notify helper for a bidirectional UART-over-BLE
              service.

    Attribute table (7 entries):
              0. Primary Service Declaration  (UUID: 55535343-fe7d-4ae5-8fa9-9fafd205e455)
              1. Char 1 Declaration           (Properties: Write + WriteWithoutResp)
              2. Char 1 Value                 (UUID: 49535343-8841-43f4-a8d4-ecbe34729bb3)
              3. Char 2 Declaration           (Properties: Read + Notify)
              4. Char 2 Value                 (UUID: 49535343-1e4d-4bd9-ba61-23c647249616)
              5. Char 2 CCCD                  (Standard Client Characteristic Configuration)
              6. Char 2 User Description      ("TX Data")

    Design:
              - Self-contained — no includes from user_define/ or multi_role/.
              - Follows the exact GATT service pattern of the SDK's DevInfo and
                multiRoleProfile services.
              - CCCD state is cleaned up on disconnection via linkDB_Register().
              - The RX callback is the sole coupling point to consumers; replace
                or chain the callback without touching this file.

    Dependencies: bcomdef.h, OSAL.h, linkdb.h, att.h, gatt.h, gatt_uuid.h,
                  gattservapp.h, uart_service.h
**************************************************************************************************/

/*********************************************************************
    INCLUDES
*/
#include "bcomdef.h"
#include "OSAL.h"
#include "linkdb.h"
#include "att.h"
#include "gatt.h"
#include "gatt_uuid.h"
#include "gattservapp.h"
#include "uart_service.h"

/*********************************************************************
    MACROS
*/

/* Number of entries in the GATT attribute table */
#define UART_SERVICE_NUM_ATTRS         7

/*
 * Distinguishing bytes for the read/write callback switch.
 *
 * Both characteristic UUIDs are stored little-endian and share the same
 * trailing "49535343-" group; they differ in byte 3 of the 16-byte array
 * (which corresponds to the first byte of the standard string's 5th group).
 *
 * Char 1 UUID: 49535343-8841-43F4-A8D4-ECBE34729BB3
 *   little-endian: B3-9B-72-34-...  → byte 3 = 0x34
 * Char 2 UUID: 49535343-1E4D-4BD9-BA61-23C647249616
 *   little-endian: 16-96-24-47-...  → byte 3 = 0x47
 */
#define UART_SERVICE_CHAR1_TAG          ((uint8)0x34)
#define UART_SERVICE_CHAR2_TAG          ((uint8)0x47)

/*********************************************************************
    CONSTANTS — UUID Definitions
*/

/*
 * UUIDs are stored as little-endian byte arrays (lowest byte first),
 * matching the SDK's GATT convention (see multiRoleProfile.c): the BLE
 * stack transmits the array byte-for-byte over the air, and the peer
 * reassembles the standard string.  If the array were in string order,
 * the peer would see the UUID reversed.
 */

/* Service UUID: 55535343-FE7D-4AE5-8FA9-9FAFD205E455
   little-endian: 55-E4-05-D2-AF-9F-A9-8F-E5-4A-7D-FE-43-53-53-55 */
CONST uint8 uartServiceUUID[ATT_UUID_SIZE] =
{
    0x55, 0xE4, 0x05, 0xD2, 0xAF, 0x9F, 0xA9, 0x8F,
    0xE5, 0x4A, 0x7D, 0xFE, 0x43, 0x53, 0x53, 0x55
};

/* Char 1 (RX) UUID: 49535343-8841-43F4-A8D4-ECBE34729BB3
   little-endian: B3-9B-72-34-BE-EC-D4-A8-F4-43-41-88-43-53-53-49 */
CONST uint8 uartChar1UUID[ATT_UUID_SIZE] =
{
    0xB3, 0x9B, 0x72, 0x34, 0xBE, 0xEC, 0xD4, 0xA8,
    0xF4, 0x43, 0x41, 0x88, 0x43, 0x53, 0x53, 0x49
};

/* Char 2 (TX) UUID: 49535343-1E4D-4BD9-BA61-23C647249616
   little-endian: 16-96-24-47-C6-23-61-BA-D9-4B-4D-1E-43-53-53-49 */
CONST uint8 uartChar2UUID[ATT_UUID_SIZE] =
{
    0x16, 0x96, 0x24, 0x47, 0xC6, 0x23, 0x61, 0xBA,
    0xD9, 0x4B, 0x4D, 0x1E, 0x43, 0x53, 0x53, 0x49
};

/*********************************************************************
    LOCAL VARIABLES
*/

static uart_service_rx_cb_t m_rx_cb = NULL;

/*********************************************************************
    Profile Attributes — variables
*/

/* Char 1 (RX): Write + WriteWithoutResp */
static uint8 uartChar1Props = GATT_PROP_WRITE | GATT_PROP_WRITE_NO_RSP;
static uint8 uartChar1Buf[ATT_MTU_SIZE];

/* Char 2 (TX): Read + Notify */
static uint8 uartChar2Props = GATT_PROP_READ | GATT_PROP_NOTIFY;
static uint8 uartChar2Buf[ATT_MTU_SIZE];
static uint16 uartChar2NotifyLen = 0;

/* Char 2 CCCD — one per possible connection */
static gattCharCfg_t uartChar2Config[GATT_MAX_NUM_CONN];

/* Char 2 User Description */
static uint8 uartChar2UserDesp[] = "TX Data\0";

/*********************************************************************
    Profile Attributes — Service wrapper
*/
static CONST gattAttrType_t uartServiceType = { ATT_UUID_SIZE, uartServiceUUID };

/*********************************************************************
    Profile Attributes — Table
*/
static gattAttribute_t uartServiceAttrTbl[UART_SERVICE_NUM_ATTRS] =
{
    /*  0 — Primary Service Declaration */
    {
        { ATT_BT_UUID_SIZE, primaryServiceUUID },
        GATT_PERMIT_READ,
        0,
        (uint8*)&uartServiceType
    },

    /*  1 — Characteristic 1 Declaration (Write + WriteWithoutResp) */
    {
        { ATT_BT_UUID_SIZE, characterUUID },
        GATT_PERMIT_READ,
        0,
        &uartChar1Props
    },

    /*  2 — Characteristic 1 Value (RX from peer) */
    {
        { ATT_UUID_SIZE, uartChar1UUID },
        GATT_PERMIT_WRITE,
        0,
        uartChar1Buf
    },

    /*  3 — Characteristic 2 Declaration (Read + Notify) */
    {
        { ATT_BT_UUID_SIZE, characterUUID },
        GATT_PERMIT_READ,
        0,
        &uartChar2Props
    },

    /*  4 — Characteristic 2 Value (TX to peer) */
    {
        { ATT_UUID_SIZE, uartChar2UUID },
        GATT_PERMIT_READ,
        0,
        uartChar2Buf
    },

    /*  5 — Characteristic 2 CCCD */
    {
        { ATT_BT_UUID_SIZE, clientCharCfgUUID },
        GATT_PERMIT_READ | GATT_PERMIT_WRITE,
        0,
        (uint8*)uartChar2Config
    },

    /*  6 — Characteristic 2 User Description */
    {
        { ATT_BT_UUID_SIZE, charUserDescUUID },
        GATT_PERMIT_READ,
        0,
        uartChar2UserDesp
    },
};

/*********************************************************************
    LOCAL FUNCTION PROTOTYPES
*/
static uint8    uartService_ReadAttrCB( uint16 connHandle, gattAttribute_t* pAttr,
                                        uint8* pValue, uint16* pLen, uint16 offset, uint8 maxLen );
static bStatus_t uartService_WriteAttrCB( uint16 connHandle, gattAttribute_t* pAttr,
                                          uint8* pValue, uint16 len, uint16 offset );
static void     uartService_HandleConnStatusCB( uint16 connHandle, uint8 changeType );

/*********************************************************************
    PROFILE CALLBACKS
*/
CONST gattServiceCBs_t uartServiceCBs =
{
    uartService_ReadAttrCB,   /* pfnReadAttrCB      */
    uartService_WriteAttrCB,  /* pfnWriteAttrCB     */
    NULL                      /* pfnAuthorizeAttrCB */
};

/*********************************************************************
    PUBLIC FUNCTIONS
*/

/*********************************************************************
    @fn      UartService_AddService

    @brief   Initialise the UART Vendor Service by registering GATT
             attributes with the GATT server.

    @param   services - services to add. This is a bit map and can
                        contain more than one service.

    @return  Success or Failure
*/
bStatus_t UartService_AddService( uint32 services )
{
    /* Initialise CCCD table — all entries start disabled */
    GATTServApp_InitCharCfg( INVALID_CONNHANDLE, uartChar2Config );

    /* Register for connection-status callbacks so CCCD state is cleaned
       up when a peer disconnects */
    linkDB_Register( uartService_HandleConnStatusCB );

    /* Register the attribute table and callbacks */
    return GATTServApp_RegisterService( uartServiceAttrTbl,
                                        GATT_NUM_ATTRS( uartServiceAttrTbl ),
                                        &uartServiceCBs );
}

/*********************************************************************
    @fn      UartService_RegisterRxCB

    @brief   Register the application callback for received data.

    @param   cb - callback function (NULL to unregister)

    @return  SUCCESS or bleInvalidRange
*/
bStatus_t UartService_RegisterRxCB( uart_service_rx_cb_t cb )
{
    if ( cb == NULL )
    {
        return bleInvalidRange;
    }

    m_rx_cb = cb;
    return SUCCESS;
}

/*********************************************************************
    @fn      UartService_SendNotify

    @brief   Send data to a connected peer via Char 2 notification.

             Looks up the CCCD state for the given connection.  If
             notifications are enabled, copies the data to the TX
             buffer and sends a Handle Value Notification.

    @param   connHandle - connection handle to send to
    @param   data       - pointer to data buffer
    @param   len        - number of bytes to send

    @return  SUCCESS if the notification was queued,
             bleNotReady if notify is not enabled for this connection,
             or another error code from the stack.
*/
bStatus_t UartService_SendNotify( uint16 connHandle, uint8* data, uint16 len )
{
    uint8 i;

    if ( data == NULL || len == 0 )
    {
        return bleInvalidRange;
    }

    /* Find the CCCD entry for this connection */
    for ( i = 0; i < GATT_MAX_NUM_CONN; i++ )
    {
        if ( uartChar2Config[i].connHandle == connHandle )
        {
            uint16 notifEnabled;
            uint16 maxLen;

            /* Check whether the peer has enabled notifications */
            notifEnabled = GATTServApp_ReadCharCfg( connHandle, &uartChar2Config[i] );

            if ( notifEnabled & GATT_CLIENT_CFG_NOTIFY )
            {
                /* A notification carries at most (ATT_MTU - 3) bytes and the
                   static TX buffer is ATT_MTU_SIZE; cap before the memcpy. */
                maxLen = (uint16)(ATT_GetCurrentMTUSize( connHandle ) - 3);

                if ( maxLen > sizeof( uartChar2Buf ) )
                {
                    maxLen = sizeof( uartChar2Buf );
                }

                if ( len > maxLen )
                {
                    len = maxLen;
                }

                /* Copy data into the attribute's value buffer */
                VOID osal_memcpy( uartChar2Buf, data, len );
                uartChar2NotifyLen = len;

                /* Send the notification */
                return GATTServApp_ProcessCharCfg( &uartChar2Config[i],
                                                    uartChar2Buf, FALSE,
                                                    uartServiceAttrTbl,
                                                    GATT_NUM_ATTRS( uartServiceAttrTbl ),
                                                    INVALID_TASK_ID );
            }
            else
            {
                return bleNotReady;
            }
        }
    }

    /* No CCCD entry found for this connection */
    return bleNotReady;
}

/*********************************************************************
    PRIVATE FUNCTIONS
*/

/*********************************************************************
    @fn      uartService_ReadAttrCB

    @brief   Read callback for the UART service.

             The GATT server layer handles reads of the service and
             characteristic declarations (primaryServiceUUID,
             characterUUID) and CCCD reads.  We only handle reads
             of the 128-bit characteristic values here.

    @return  SUCCESS or ATT error code
*/
static uint8 uartService_ReadAttrCB( uint16 connHandle, gattAttribute_t* pAttr,
                                     uint8* pValue, uint16* pLen,
                                     uint16 offset, uint8 maxLen )
{
    /* Authorisation check */
    if ( gattPermitAuthorRead( pAttr->permissions ) )
    {
        return ATT_ERR_INSUFFICIENT_AUTHOR;
    }

    /* No long (blob) reads on this service */
    if ( offset > 0 )
    {
        return ATT_ERR_ATTR_NOT_LONG;
    }

    /* Only 128-bit UUIDs reach this point (16-bit standard UUIDs are
       handled by gattserverapp internally) */
    if ( pAttr->type.len == ATT_UUID_SIZE )
    {
        uint8 tag = pAttr->type.uuid[3];

        switch ( tag )
        {
        case UART_SERVICE_CHAR2_TAG:
        {
            uint16 len = uartChar2NotifyLen;
            uint16 mtu = (uint16)(ATT_GetCurrentMTUSize( connHandle ) - 1);

            /* Never return more than the negotiated ATT MTU or the caller's
               buffer size. */
            if ( len > mtu )
            {
                len = mtu;
            }

            if ( len > maxLen )
            {
                len = maxLen;
            }

            *pLen = len;
            VOID osal_memcpy( pValue, pAttr->pValue, len );
            break;
        }

        default:
            *pLen = 0;
            return ATT_ERR_ATTR_NOT_FOUND;
        }
    }
    else
    {
        *pLen = 0;
        return ATT_ERR_ATTR_NOT_FOUND;
    }

    return SUCCESS;
}

/*********************************************************************
    @fn      uartService_WriteAttrCB

    @brief   Write callback for the UART service.

             Handles:
               - Char 1 writes  → forward data to the registered RX callback
               - CCCD writes    → delegate to GATTServApp_ProcessCCCWriteReq

    @return  SUCCESS or ATT error code
*/
static bStatus_t uartService_WriteAttrCB( uint16 connHandle, gattAttribute_t* pAttr,
                                          uint8* pValue, uint16 len, uint16 offset )
{
    /* Authorisation check */
    if ( gattPermitAuthorWrite( pAttr->permissions ) )
    {
        return ATT_ERR_INSUFFICIENT_AUTHOR;
    }

    /* 128-bit UUID → characteristic value write (Char 1 RX) */
    if ( pAttr->type.len == ATT_UUID_SIZE )
    {
        uint8 tag = pAttr->type.uuid[3];

        switch ( tag )
        {
        case UART_SERVICE_CHAR1_TAG:
            /* Forward the received data directly to the consumer;
               pValue is only valid for the duration of this callback. */
            if ( m_rx_cb != NULL )
            {
                m_rx_cb( connHandle, pValue, len );
            }
            break;

        default:
            /* Unknown 128-bit UUID — shouldn't be writable */
            return ATT_ERR_ATTR_NOT_FOUND;
        }
    }
    /* 16-bit UUID → CCCD write */
    else if ( pAttr->type.len == ATT_BT_UUID_SIZE )
    {
        uint16 uuid = BUILD_UINT16( pAttr->type.uuid[0], pAttr->type.uuid[1] );

        switch ( uuid )
        {
        case GATT_CLIENT_CHAR_CFG_UUID:
            return GATTServApp_ProcessCCCWriteReq( connHandle, pAttr, pValue, len,
                                                    offset, GATT_CLIENT_CFG_NOTIFY );

        default:
            return ATT_ERR_ATTR_NOT_FOUND;
        }
    }

    return SUCCESS;
}

/*********************************************************************
    @fn      uartService_HandleConnStatusCB

    @brief   Link DB callback — resets CCCD state when a peer disconnects.
*/
static void uartService_HandleConnStatusCB( uint16 connHandle, uint8 changeType )
{
    /* Ignore loopback */
    if ( connHandle == LOOPBACK_CONNHANDLE )
    {
        return;
    }

    /* Reset CCCD on disconnect */
    if ( ( changeType == LINKDB_STATUS_UPDATE_REMOVED ) ||
         ( ( changeType == LINKDB_STATUS_UPDATE_STATEFLAGS ) &&
           ( !linkDB_Up( connHandle ) ) ) )
    {
        GATTServApp_InitCharCfg( connHandle, uartChar2Config );
    }
}

/*==========================================================================
 * @fn      UartService_IsNotifyEnabled
 *
 * @brief   TRUE if the peer enabled notifications on Char 2.
 *==========================================================================*/
bool UartService_IsNotifyEnabled( uint16 connHandle )
{
    uint8 i;

    for ( i = 0; i < GATT_MAX_NUM_CONN; i++ )
    {
        if ( uartChar2Config[i].connHandle == connHandle )
        {
            return ( GATTServApp_ReadCharCfg( connHandle, &uartChar2Config[i] )
                     & GATT_CLIENT_CFG_NOTIFY ) != 0;
        }
    }

    return FALSE;
}

/*********************************************************************
*********************************************************************/
