/**************************************************************************************************
    Filename:       multi_role.c
    Revised:
    Revision:

    Description:    This file contains the Simple BLE Central sample application
                  for use with the Bluetooth Low Energy Protocol Stack.

**************************************************************************************************/

/*
    TODO:list
    1.multiple host lib
        (1).single master host lib -- maximum connection number equal to one ( 2K SRAM )
        (2).multi-role master host lib,maximum 8 commection supported
        (3).simultaneously 8 SMP
    2.multi role scheduler optimize(2's pointer)
    3.scan and initiating default parameter : eg scan/initiating whitelist parameter and so on.
    4.multi role active scan , no scan response data report
    5.multi role project system clock 16MHz not supported
    6.device in whitelist which has been bonded,  automatically link after reset(shall detected this in scan done event call back function ).
    7.what's high duty cycle in link mode
    8.multi role as master's action after establish sussess(first connection and re-connection should support different action--can use user flash area)
*/
/*********************************************************************
    INCLUDES
*/
#include <stdio.h>
#include <string.h>
#include "bcomdef.h"
#include "OSAL.h"
#include "OSAL_PwrMgr.h"
#include "OSAL_bufmgr.h"
#include "gatt.h"
#include "ll.h"
#include "hci.h"
#include "gap.h"
#include "gapgattserver.h"
#include "gattservapp.h"
#include "multi.h"
#include "gapbondmgr.h"
#include "ll_common.h"
#include "log.h"
#include "hci.h"
#include "error.h"
#include "gpio.h"
#include "pwrmgr.h"
#include "devinfoservice.h"
#include "gatt_profile_uuid.h"
#include "multiRoleProfile.h"
#include "multi_role.h"
#include "multi_schedule.h"
#include "OSAL_Clock.h"
#include "app_event.h"
#include "uart_service.h"
#include "ping_app.h"
#include "ping_link.h"
#ifdef PHY_OTA_ENABLE
    #include "ota_app_service.h"
#endif
/*********************************************************************
    MACROS
*/



/*********************************************************************
    CONSTANTS
*/
// unit 1.25ms (6 = 7.5ms, BLE minimum; 40 = 50ms default)
#define DEFAULT_CONN_MIN_INTV                   6       /* 6 * 1.25ms = 7.5ms (same as working bc9c421dd) */

// The pinger controls the connection interval explicitly with AT+CONNINT.
// Keep the peripheral from issuing its own update request at connect time so
// the measurement conditions are reproducible.
#define DEFAULT_ENABLE_UPDATE_REQUEST         FALSE

// Connection Pause Peripheral time value (in 1000ms)
#define DEFAULT_CONN_PAUSE_PERIPHERAL           1

#define DEFAULT_ADV_INTV                        48

#define DEFAULT_SCAN_RSP_RSSI_MIN               -127    /* accept any RSSI */

#define DEFAULE_SCAN_MAX_NUM                    10
// Scan duration in ms
#define DEFAULT_SCAN_DURATION                   20

// Slave latency to use if automatic parameter update request is enabled
#define DEFAULT_UPDATE_SLAVE_LATENCY          0

// Supervision timeout value (units of 10ms) if automatic parameter update request is enabled
#define DEFAULT_UPDATE_CONN_TIMEOUT           200

// Discovey mode (limited, general, all)
#define DEFAULT_DISCOVERY_MODE                DEVDISC_MODE_ALL

// TRUE to use active scan
#define DEFAULT_DISCOVERY_ACTIVE_SCAN         TRUE

// TRUE to use white list during discovery
#define DEFAULT_DISCOVERY_WHITE_LIST          FALSE

// TRUE to use high scan duty cycle when creating link
#define DEFAULT_LINK_HIGH_DUTY_CYCLE          FALSE

// TRUE to use white list when creating link
#define DEFAULT_LINK_WHITE_LIST               FALSE

#define DEFAULT_ACTION_AFTER_LINK           ( GAPMULTI_CENTRAL_MTU_EXCHANGE | GAPMULTI_CENTRAL_DLE_EXCHANGE | GAPMULTI_CENTRAL_SDP )

// Default passcode
#define DEFAULT_PASSCODE                      123456

// Plaintext link: the demo uses no pairing/bonding.
#define DEFAULT_PAIRING_MODE                  GAPBOND_PAIRING_MODE_NO_PAIRING

// Default MITM mode (TRUE to require passcode or OOB when pairing)
#define DEFAULT_MITM_MODE                     FALSE

// Default bonding mode, TRUE to bond
#define DEFAULT_BONDING_MODE                  FALSE

// Default GAP bonding I/O capabilities
#define DEFAULT_IO_CAPABILITIES               GAPBOND_IO_CAP_NO_INPUT_NO_OUTPUT //GAPBOND_IO_CAP_DISPLAY_ONLY

// Default service discovery timer delay in ms
#define DEFAULT_SVC_DISCOVERY_DELAY           1000

// TRUE to filter discovery results on desired service UUID
#define DEFAULT_DEV_DISC_BY_SVC_UUID          TRUE

#define INVALID_STATUS                          0xFFFF

#define DEFAULT_ENABLE_HID                      FALSE


/*********************************************************************
    GLOBAL VARIABLES
*/
uint16 MR_WakeupCnt = 0;

/*********************************************************************
    EXTERNAL VARIABLES
*/

/*********************************************************************
    EXTERNAL FUNCTIONS
*/

/*********************************************************************
    LOCAL VARIABLES
*/
//static uint16 multiRole_wrChar_handle = 0;

// Task ID for internal task/event processing
uint8 multiRole_TaskId;

// Radio pause flag for UART firmware upgrade. When set, the role stops
// advertising/scanning/link-establishment and suppresses self re-arm in the
// async callbacks (Establish/Terminate/ScanDone/EachScan) until a soft reset.
static volatile uint8 s_radioPaused = 0;
//
//MultiRoleApp_Link_t g_MRLink[MAX_CONNECTION_NUM];

/*********************************************************************
    LOCAL FUNCTIONS
*/
#if ( MAX_CONNECTION_SLAVE_NUM > 0 )
    static void multiRoleAPP_AdvInit(void);
    static void multiRole_setup_adv_scanRspData(uint8 idx);
    static void multiRoleProfileChangeCB( uint16 connHandle,uint16 paramID, uint16 len );
#endif

#if( MAX_CONNECTION_MASTER_NUM > 0)
    static void multiRoleAPP_ScIn_Init(void);
    static void multiRoleSDPCB(void* msg );
    static void multiRoleNotifyCB(uint16 connHandle,uint16 len,uint8* data );
    static void multiRoleEachScanCB( gapDeviceInfoEvent_t* pPkt );
    static void multiRoleScanDoneCB( void );
#endif
static void multiRoleAPP_ComInit(void);
static void multiRoleEstablishCB( uint8 status, uint16 connHandle,GAPMultiRole_State_t role,uint8 perIdx,uint8* addr );
static void multiRoleTerminateCB( uint16 connHandle,GAPMultiRole_State_t role,uint8 perIdx,uint8 reason );
static void multiRoleApp_ProcessOSALMsg( osal_event_hdr_t* pMsg );
static void multiRoleAppProcessGATTMsg( gattMsgEvent_t* pMsg );
extern void ll_dbg_show(void);

extern void TRNG_INIT(void);
extern uint8_t TRNG_Rand(uint8_t* buf,uint8_t len);
extern uint8 gapMultiRole_TaskID;
/*********************************************************************
    LOCAL VARIABLES
*/
// TRUE if boot mouse enabled
uint8 hidBootMouseEnabled = FALSE;


/*********************************************************************
    PROFILE CALLBACKS
*/
// GAP Role Callbacks
static const gapMultiRolesCBs_t multiRoleCB =
{
    #if( MAX_CONNECTION_MASTER_NUM > 0)
    multiRoleEachScanCB,
    multiRoleScanDoneCB,
    multiRoleSDPCB,
    multiRoleNotifyCB,
    #endif
    multiRoleEstablishCB,
    multiRoleTerminateCB,
};



#if ( MAX_CONNECTION_SLAVE_NUM > 0 )
// GATT Profile Callbacks
static multiProfileCBs_t multiRole_ProfileCBs =
{
    multiRoleProfileChangeCB,    // Charactersitic value change callback
//  #else
};
#endif
/*********************************************************************
    PUBLIC FUNCTIONS
*/

/*********************************************************************
    @fn      SimpleBLECentral_Init

    @brief   Initialization function for the Simple BLE Central App Task.
            This is called during initialization and should contain
            any application specific initialization (ie. hardware
            initialization/setup, table initialization, power up
            notification).

    @param   task_id - the ID assigned by OSAL.  This ID should be
                      used to send messages and set timers.

    @return  none
*/
void multiRoleApp_Init( uint8 task_id )
{
    multiRole_TaskId = task_id;
    uint8   roleProfile = 0;
    TRNG_INIT();
    ping_app_init(task_id);
    #if ( MAX_CONNECTION_SLAVE_NUM > 0 )
    {
        roleProfile |= GAP_PROFILE_PERIPHERAL;
        multiRoleAPP_AdvInit();
        llInitFeatureSetDLE(TRUE);
        ping_link_init();               /* DLE/2M/Coded features, no auto PHY */
        // Initialize GATT attributes
        GGS_AddService( GATT_ALL_SERVICES );         // GAP
        GATTServApp_AddService( GATT_ALL_SERVICES ); // GATT attributes
        #ifdef PHY_OTA_ENABLE
        ota_app_AddService();
        #endif
        MultiProfile_AddService( GATT_ALL_SERVICES );  // Simple GATT Profile
        MultiProfile_RegisterAppCBs(&multiRole_ProfileCBs);
        UartService_AddService( GATT_ALL_SERVICES );   // UART Vendor Service (Service 5)
    }
    #endif
    #if ( MAX_CONNECTION_MASTER_NUM > 0 )
    {
        roleProfile |= GAP_PROFILE_CENTRAL;
        multiRoleAPP_ScIn_Init();
        LOG("Start muliSchedule_config \n");
    }
    #endif
    GAPMultiRole_SetParameter( GAPMULTIROLE_PROFILEROLE,sizeof(uint8),&roleProfile);
    multiRoleAPP_ComInit();
    #if( DEFAULT_PAIRING_MODE > GAPBOND_PAIRING_MODE_NO_PAIRING)
    // Setup the GAP Bond Manager
    {
        uint32 passkey = DEFAULT_PASSCODE;
        uint8 pairMode = GAPBOND_PAIRING_MODE_INITIATE;   // GAPBOND_PAIRING_MODE_NO_PAIRING
        uint8 mitm = DEFAULT_MITM_MODE;
        uint8 ioCap = DEFAULT_IO_CAPABILITIES;
        uint8 bonding = DEFAULT_BONDING_MODE;
        uint8 syncWL = TRUE;
        GAPBondMgr_SetParameter( GAPBOND_DEFAULT_PASSCODE, sizeof( uint32 ), &passkey );
        GAPBondMgr_SetParameter( GAPBOND_PAIRING_MODE, sizeof( uint8 ), &pairMode );
        GAPBondMgr_SetParameter( GAPBOND_MITM_PROTECTION, sizeof( uint8 ), &mitm );
        GAPBondMgr_SetParameter( GAPBOND_IO_CAPABILITIES, sizeof( uint8 ), &ioCap );
        GAPBondMgr_SetParameter( GAPBOND_BONDING_ENABLED, sizeof( uint8 ), &bonding );
        // If a bond is created, the HID Device should write the address of the
        // HID Host in the HID Device controller's white list and set the HID
        // Device controller's advertising filter policy to 'process scan and
        // connection requests only from devices in the White List'.
        GAPBondMgr_SetParameter( GAPBOND_AUTO_SYNC_WL, sizeof( uint8 ), &syncWL );
    }
    #endif
    osal_set_event( multiRole_TaskId, START_DEVICE_EVT );
}

/*********************************************************************
    @fn      SimpleBLECentral_ProcessEvent

    @brief   Simple BLE Central Application Task event processor.  This function
            is called to process all events for the task.  Events
            include timers, messages and any other user defined events.

    @param   task_id  - The OSAL assigned task ID.
    @param   events - events to process.  This is a bit map and can
                     contain more than one event.

    @return  events not processed
*/
#define CCCD_NUM    (MAX_CONNECTION_MASTER_NUM*2)
struct save_cccd_type
{
    uint16_t conn_handle;
    uint16_t char_handle;
    bool wr_cccd_flag;
};
struct save_cccd_type mater_write_cccd[CCCD_NUM];
uint16 multiRoleApp_ProcessEvent( uint8 task_id, uint16 events )
{
    VOID task_id; // OSAL required parameter that isn't used in this function
    uint8   numConns;

    if ( events & SYS_EVENT_MSG )
    {
        uint8* pMsg;

        if ( (pMsg = osal_msg_receive( multiRole_TaskId )) != NULL )
        {
            multiRoleApp_ProcessOSALMsg( (osal_event_hdr_t*)pMsg );
            // Release the OSAL message
            VOID osal_msg_deallocate( pMsg );
        }

        // return unprocessed events
        return (events ^ SYS_EVENT_MSG);
    }

    /* Ping protocol events: AT command completion, TX/timeout timers,
       auto-DLE retries and the sample dump. */
    events = ping_app_process_event( events );

    if ( events & START_DEVICE_EVT )
    {
        // Start the Device
        GAPMultiRole_StartDevice( (gapMultiRolesCBs_t*)&multiRoleCB, &numConns);

        if( numConns > MAX_NUM_LL_CONN )
            LOG("MAX Connection NUM configuration error\n");
        else
            LOG("MAX available connection %d\n",numConns);

        /* Start only the scheduler node for the selected role.  The other
           role's node stays disabled so the pinger does not advertise and
           the responder does not scan. */
        ping_app_start_radio();

        osal_start_reload_timer(multiRole_TaskId,MULTIROLE_PERIOD_EVT,5000);

        return ( events ^ START_DEVICE_EVT );
    }

    if( events & MULTIROLE_PERIOD_EVT )
    {
        //ll_dbg_show();
        return ( events ^ MULTIROLE_PERIOD_EVT );
    }

    if( events & MULTIROLE_WRCCCD_EVT )
    {
        for (size_t k = 0; k < CCCD_NUM; k++)
        {
            if(mater_write_cccd[k].wr_cccd_flag == true)
            {
                attWriteReq_t pReq;
                pReq.sig = 0;
                pReq.cmd = 0;
                pReq.handle = mater_write_cccd[k].char_handle;
                pReq.len = 2;
                pReq.value[0] = (unsigned char)(GATT_CLIENT_CFG_NOTIFY);
                pReq.value[1] = (unsigned char)(GATT_CLIENT_CFG_NOTIFY >> 8);
                bStatus_t status = GATT_WriteCharValue(mater_write_cccd[k].conn_handle,&pReq,multiRole_TaskId);

                if(status == SUCCESS)
                {
                    mater_write_cccd[k].wr_cccd_flag = false;
                    LOG("WR CCCD SUCCESS:%d\n", mater_write_cccd[k].conn_handle);
                }
                else if(status == INVALIDPARAMETER)
                {
                    mater_write_cccd[k].wr_cccd_flag = false;
                    LOG("WR CCCD INVALIDPARAMETER:%d\n", mater_write_cccd[k].conn_handle);
                }
                else
                {
                    LOG("WR CCCD ERROR : %d, %d\n",status, mater_write_cccd[k].conn_handle);
                    osal_start_timerEx(multiRole_TaskId, MULTIROLE_WRCCCD_EVT, 1000);
                }
            }
        }

        return ( events ^ MULTIROLE_WRCCCD_EVT );
    }

    // Discard unknown events
    return 0;
}

/*********************************************************************
    @fn      multiRole_PauseRadio

    @brief   Pause the BLE radio for a UART firmware upgrade session.

             Stops any in-progress scan, terminates every established link,
             aborts a pending link-create and removes all radio scheduler
             nodes (advertising / scanning / initiating). The role's async
             callbacks are guarded by s_radioPaused so nothing re-arms the
             radio afterwards. The device is soft-reset at the end of the
             upgrade (success or abort), which restores BLE to normal.

    @param   none

    @return  none
*/
void multiRole_PauseRadio( void )
{
    /* Gate async callbacks FIRST: a racing Establish/Terminate/Scan event
       must not re-enable advertising or re-queue scan/initiator nodes. */
    s_radioPaused = 1;

    /* 1) stop any in-progress device discovery (scan) */
    (void)GAPMultiRole_CancelDiscovery();

    /* 2) tear down every established link, then abort a pending link-create */
    (void)GAPMultiRole_TerminateConnection( GAP_CONNHANDLE_ALL );    /* 0xFFFF */
    (void)GAPMultiRole_TerminateConnection( GAP_CONNHANDLE_INIT );   /* 0xFFFE */

    /* 3) remove the radio scheduler nodes (the scheduler is what actually
          opens the RF). muliSchedule_config(MULTI_SCH_ADV_MODE, en_flag)
          with en_flag bit0=0 runs the disable path and, for each selected
          adv slot (bits 4..), calls GAP_EndDiscoverable() before deleting
          the node. SCAN/INITIATOR disable delete their single node. */
    #if ( MAX_CONNECTION_SLAVE_NUM > 0 )
    {
        uint32 advMask = 0;

        for ( uint8 i = 0; i < MAX_CONNECTION_SLAVE_NUM; i++ )
        {
            advMask |= (1UL << (4 + i));
        }

        if ( advMask != 0 )
        {
            (void)muliSchedule_config( MULTI_SCH_ADV_MODE, advMask );
        }
    }
    #endif

    #if ( MAX_CONNECTION_MASTER_NUM > 0 )
    (void)muliSchedule_config( MULTI_SCH_SCAN_MODE,      0x00 );
    (void)muliSchedule_config( MULTI_SCH_INITIATOR_MODE, 0x00 );
    #endif
}


static void multiRoleAPP_ComInit(void)
{
    uint16 desired_min_interval = DEFAULT_CONN_MIN_INTV ;
    uint16 desired_slave_latency = DEFAULT_UPDATE_SLAVE_LATENCY;
    uint16 desired_conn_timeout = DEFAULT_UPDATE_CONN_TIMEOUT;
    GAPMultiRole_SetParameter( GAPMULTIROLE_MIN_CONN_INTERVAL, sizeof( uint16 ), &desired_min_interval);
    GAPMultiRole_SetParameter( GAPMULTIROLE_MAX_CONN_INTERVAL, sizeof( uint16 ), &desired_min_interval);
    GAPMultiRole_SetParameter( GAPMULTIROLE_SLAVE_LATENCY, sizeof( uint16 ), &desired_slave_latency);
    GAPMultiRole_SetParameter( GAPMULTIROLE_TIMEOUT_MULTIPLIER, sizeof( uint16 ), &desired_conn_timeout);
}

/*********************************************************************
    @fn      simpleBLECentral_ProcessOSALMsg

    @brief   Process an incoming task message.

    @param   pMsg - message to process

    @return  none
*/
static void multiRoleApp_ProcessOSALMsg( osal_event_hdr_t* pMsg )
{
    switch ( pMsg->event )
    {
    case GATT_MSG_EVENT:
        multiRoleAppProcessGATTMsg( (gattMsgEvent_t*) pMsg );
        break;
    }
}

static void multiRoleAppProcessGATTMsg( gattMsgEvent_t* pMsg )
{
    switch( pMsg->method )
    {
    case ATT_ERROR_RSP:
    {
        LOG("pMsg->msg.errorRsp.handle %d\n",pMsg->msg.errorRsp.handle);
        LOG("pMsg->msg.errorRsp.reqOpcode %d\n",pMsg->msg.errorRsp.reqOpcode);
        LOG("pMsg->msg.errorRsp.errCode %d\n",pMsg->msg.errorRsp.errCode);
    }
    break;

    case ATT_WRITE_RSP:
    {
        /* In AT+PING mode 1 the round trip ends at the ATT write response. */
        ping_app_on_att_write_rsp(pMsg->connHandle);
    }
    break;

    default:
        break;
    }
}

static void multiRoleEstablishCB( uint8 status,uint16 connHandle,GAPMultiRole_State_t role,uint8 perIdx,uint8* addr )
{
    /* Radio pause (UART FW upgrade): never keep a link that slipped in and
       do not run the normal success/failure re-arm logic. */
    if ( s_radioPaused )
    {
        if ( status == SUCCESS )
        {
            (void)GAPMultiRole_TerminateConnection( connHandle );
        }

        return;
    }

    if( status == SUCCESS )
    {
        LOG("Establish success connHandle %d,role %d\n",connHandle,role);
        LOG("Establish success connHandle %d,perIdx %d\n",connHandle,perIdx);

        /*
         * Notify the application event layer so that consumer modules
         * (e.g. AT command UART) can report the connection asynchronously.
         * The event struct is stack-allocated and only valid for the
         * duration of this callback — consumers must copy if needed.
         */
        {
            ble_conn_evt_t evt;
            evt.connHandle = connHandle;
            evt.role       = (uint8_t)role;
            evt.perIdx     = perIdx;
            (void)memcpy(evt.addr, addr, 6);
            app_event_notify(APP_EVT_BLE_CONNECTED, &evt);
        }

        /* Let the ping module track the link (and stop scanning once the
           pinger has its single peer). */
        ping_app_on_connect(connHandle, (uint8_t)role);

        if( role == Master_Role )
        {
            #if( MAX_CONNECTION_MASTER_NUM > 0)
            if(osal_memcmp(addr, g_multi_init_timeout.conn_addr, 6))
            {
                osal_memset(&g_multi_init_timeout, 0, sizeof(g_multi_init_timeout));
            }

            /* The pinger wants exactly one peer; do not re-arm the scan.
               Any further scanning would only add radio activity/jitter. */
            if (ping_app_role() == PING_ROLE_PINGER)
            {
                return;
            }

            ///del the current node when the establishment is successful in multi_schedule.c
            // muliSchedule_config( MULTI_SCH_INITIATOR_MODE, 0x00 );
            ///bugfix: multi add init node 2022 08 05
            if( multiGetSlaveConnList() != NULL )
            {
                uint8_t scan_node_num = 0, curr_master_conn_num = 0;
                scan_node_num = multiRole_findScanNode();
                curr_master_conn_num = multiLinkGetMasterConnNum();
                if(scan_node_num < (MAX_CONNECTION_MASTER_NUM - curr_master_conn_num))
                {
                    multi_role_add_init_node();
                }
                else
                {
                    restart_multi_schedule_process();
                }
            }
            else
            {
                multi_role_add_scan_node();
            }
            #endif
        }
        else
        {
            // slave role establish success, delete advertising schedule node
            // note: est conn success, del the busy node (ADV node) by calling the multiConfigLink_status function in the multiconfig. c file
        }
    }
    else
    {
        LOG("Establish failure status %02x, %d\n",status, connHandle);
        #if( MAX_CONNECTION_MASTER_NUM > 0)
        /// need judge curr node role 2022 08 05
        multiScehdule_t* bNode = multiRole_findBusyNode();

        if( bNode != NULL && (bNode->role == initiator) )
        {
            extern void multiChangeCurrentConnNodeOrder(void);
            /// change current conn node order,prevent constant connection to this conn node
            multiChangeCurrentConnNodeOrder();
            muliSchedule_config( MULTI_SCH_INITIATOR_MODE, 0x00 );

            GAPMultiRoleCentralDev_t* node_curr = multiGetSlaveConnList();
            if( node_curr != NULL )
            {
                if(osal_memcmp(node_curr->addr, g_multi_init_timeout.conn_addr, 6) == 0)
                {
                    osal_memset(&g_multi_init_timeout, 0, sizeof(g_multi_init_timeout));
                }
                else
                {
                    if(status == bleGAPConnNotAcceptable)
                    {
                        uint32_t cur_time = osal_getClock();
                        uint32_t diff_time = cur_time>=g_multi_init_timeout.conn_start_time?(cur_time-g_multi_init_timeout.conn_start_time):
                                                                                            (0x100000000-g_multi_init_timeout.conn_start_time+cur_time);
                        if(diff_time >= CONNECT_MAX_TIME)
                        {
                            osal_memset(&g_multi_init_timeout, 0, sizeof(g_multi_init_timeout));
                            multiDelCurrentConnNode();
                            multi_role_add_scan_node();
                            return;
                        }
                    }
                }
                multi_role_add_init_node();
            }
            else
            {
                AT_LOG("Establish failure\n");
                // muliSchedule_config( MULTI_SCH_SCAN_MODE, 0x01 );
            }
        }

        #endif
    }
}

static void multiRoleTerminateCB( uint16 connHandle,GAPMultiRole_State_t role,uint8 perIdx,uint8 reason )
{
    LOG("Terminate connHandle %d,role %d,perIdx %d, reason %d\n",connHandle,role,perIdx,reason );

    /*
     * Notify the application event layer of disconnection.
     * Consumer modules (e.g. AT UART) receive this as an
     * unsolicited +EVENT:BLE_DISCONNECTED report.
     */
    {
        ble_disconn_evt_t evt;
        evt.connHandle = connHandle;
        evt.role       = (uint8_t)role;
        evt.perIdx     = perIdx;
        evt.reason     = reason;
        app_event_notify(APP_EVT_BLE_DISCONNECTED, &evt);
    }

    ping_app_on_disconnect( connHandle );

    /* Radio pause (UART FW upgrade): report the event above but do NOT
       re-enable advertising or re-queue scan/initiator nodes. */
    if ( s_radioPaused )
    {
        return;
    }

    #if ( MAX_CONNECTION_SLAVE_NUM > 0 )

    if( role == Slave_Role && ping_app_role() == PING_ROLE_RESPONDER )
    {
        // 0x01 : enable flag
        uint32 en_flag = ( 1 << ( 4 + perIdx) ) | 0x01 ;

        if( SCH_SUCCESS == muliSchedule_config( MULTI_SCH_ADV_MODE, en_flag ) )
        {
            LOG("Multi Role advertising scheduler re-enable success :%d\n",perIdx);
        }
    }

    #endif
    #if( MAX_CONNECTION_MASTER_NUM > 0)

    if( role == Master_Role && ping_app_role() == PING_ROLE_PINGER )
    {
        if( multiGetSlaveConnList() != NULL )
        {
            ///bugfix: multi add init node 2022 08 05
            uint8_t scan_node_num = 0, curr_master_conn_num = 0;
            scan_node_num =  multiRole_findScanNode();
            curr_master_conn_num = multiLinkGetMasterConnNum();

            if(scan_node_num < (MAX_CONNECTION_MASTER_NUM - curr_master_conn_num))
            {
                multi_role_add_init_node();
            }
            else
            {
                ///2023 04 25 add: restart multi schedule state machine
                restart_multi_schedule_process();
            }
        }
        else
        {
            multi_role_add_scan_node();
        }
    }

    #endif
}

#if ( MAX_CONNECTION_SLAVE_NUM > 0 )
static void multiRoleAPP_AdvInit(void)
{
    // advertising channel map
    uint8 advChnMap = GAP_ADVCHAN_37 | GAP_ADVCHAN_38 | GAP_ADVCHAN_39;
    GAPMultiRole_SetParameter( GAPMULTIROLE_ADV_CHANNEL_MAP, sizeof(uint8), &advChnMap);
    // only support undirect connectable advertise
    uint8 advType = LL_ADV_CONNECTABLE_UNDIRECTED_EVT;
    GAPMultiRole_SetParameter( GAPMULTIROLE_ADV_EVENT_TYPE, sizeof( uint8 ), &advType);
    // peripheral device delay of Conndelay seconds initiate  parameter update request
    uint8 param_update_enable = DEFAULT_ENABLE_UPDATE_REQUEST;
    GAPMultiRole_SetParameter( GAPMULTIROLE_PARAM_UPDATE_ENABLE,sizeof( uint8 ), &param_update_enable);
    uint16 Conndelay = DEFAULT_CONN_PAUSE_PERIPHERAL;
    GAPMultiRole_SetParameter( TGAP_CONN_PAUSE_PERIPHERAL,sizeof(uint16), &Conndelay);
    uint8 advFilterPolicy = GAP_FILTER_POLICY_ALL;
    GAPMultiRole_SetParameter(GAPMULTIROLE_ADV_FILTER_POLICY,sizeof( uint8 ),&advFilterPolicy);
    // limit & general & connection discovery mode use the same advertising interval
    GAP_SetParamValue( TGAP_GEN_DISC_ADV_INT_MIN,DEFAULT_ADV_INTV);
    GAP_SetParamValue( TGAP_GEN_DISC_ADV_INT_MAX,DEFAULT_ADV_INTV);
    GAP_SetParamValue( TGAP_LIM_DISC_ADV_INT_MIN,DEFAULT_ADV_INTV);
    GAP_SetParamValue( TGAP_LIM_DISC_ADV_INT_MIN,DEFAULT_ADV_INTV);
    GAP_SetParamValue( TGAP_CONN_ADV_INT_MIN,DEFAULT_ADV_INTV);
    GAP_SetParamValue( TGAP_CONN_ADV_INT_MAX,DEFAULT_ADV_INTV);

    for( uint8 i=0; i<MAX_CONNECTION_SLAVE_NUM; i++)
        multiRole_setup_adv_scanRspData(i);

    // GAP GATT Attributes -- device name & appearance ...
    GGS_SetParameter( GGS_DEVICE_NAME_ATT, PING_DEVICE_NAME_LEN,
                      (uint8*) PING_DEVICE_NAME );
}
void multiRoleProfileChangeCB( uint16 connHandle,uint16 paramID, uint16 len )
{
    uint8 newValue[ATT_MTU_SIZE];

    switch( paramID )
    {
    case MULTIPROFILE_CHAR1:
        MultiProfile_GetParameter( connHandle,MULTIPROFILE_CHAR1, newValue );
        MultiProfile_Notify(connHandle,MULTIPROFILE_CHAR2,len,newValue);
        break;

    case MULTIPROFILE_CHAR2:
        MultiProfile_GetParameter( connHandle,MULTIPROFILE_CHAR2, newValue );
        break;

    default:
        break;
    }
}

static void multiRole_setup_adv_scanRspData(uint8 idx)
{
    /*
     * Advertising data: flags + complete local name.  The pinger filters on
     * the name in the advertising data (not the scan response), so the same
     * name is also placed in the scan response for passive/active scanners.
     */
    uint8 gapMultiRole_AdvertData[5 + PING_DEVICE_NAME_LEN];
    uint8 gapMultiRole_ScanRspData[2 + PING_DEVICE_NAME_LEN];
    uint8 i;

    gapMultiRole_AdvertData[0] = 0x02;
    gapMultiRole_AdvertData[1] = GAP_ADTYPE_FLAGS;
    gapMultiRole_AdvertData[2] = GAP_ADTYPE_FLAGS_GENERAL |
                                  GAP_ADTYPE_FLAGS_BREDR_NOT_SUPPORTED;
    gapMultiRole_AdvertData[3] = (uint8)(PING_DEVICE_NAME_LEN + 1);
    gapMultiRole_AdvertData[4] = GAP_ADTYPE_LOCAL_NAME_COMPLETE;
    for (i = 0; i < PING_DEVICE_NAME_LEN; i++)
        gapMultiRole_AdvertData[5 + i] = (uint8)PING_DEVICE_NAME[i];

    gapMultiRole_ScanRspData[0] = (uint8)(PING_DEVICE_NAME_LEN + 1);
    gapMultiRole_ScanRspData[1] = GAP_ADTYPE_LOCAL_NAME_COMPLETE;
    for (i = 0; i < PING_DEVICE_NAME_LEN; i++)
        gapMultiRole_ScanRspData[2 + i] = (uint8)PING_DEVICE_NAME[i];

    multiSchedule_advParam_init(idx, GAPMULTIROLE_ADVERT_DATA,
                                sizeof(gapMultiRole_AdvertData),
                                gapMultiRole_AdvertData);
    multiSchedule_advParam_init(idx, GAPMULTIROLE_SCAN_RSP_DATA,
                                sizeof(gapMultiRole_ScanRspData),
                                gapMultiRole_ScanRspData);
}

#endif

#if( MAX_CONNECTION_MASTER_NUM > 0)

static void multiRoleAPP_ScIn_Init(void)
{
    // expect connection parameter
    uint16 EstMIN = DEFAULT_CONN_MIN_INTV;
    GAP_SetParamValue( TGAP_CONN_EST_INT_MIN, EstMIN );
    GAP_SetParamValue( TGAP_CONN_EST_INT_MAX, EstMIN );
    GAP_SetParamValue( TGAP_CONN_EST_SUPERV_TIMEOUT,DEFAULT_UPDATE_CONN_TIMEOUT );
    // default scan duration
    GAP_SetParamValue( TGAP_GEN_DISC_SCAN, DEFAULT_SCAN_DURATION );
    GAP_SetParamValue( TGAP_LIM_DISC_SCAN, DEFAULT_SCAN_DURATION );
    uint8 maxScanNum = DEFAULE_SCAN_MAX_NUM;
    GAPMultiRole_SetParameter(GAPMULTIROLE_MAX_SCAN_RES,sizeof( uint8 ), &maxScanNum);
    uint8 scanMode = DEFAULT_DISCOVERY_MODE;
    GAPMultiRole_SetParameter(GAPMULTIROLE_SCAN_MODE,sizeof( uint8 ), &scanMode);
    uint8 activeScan = DEFAULT_DISCOVERY_ACTIVE_SCAN;
    GAPMultiRole_SetParameter(GAPMULTIROLE_ACTIVE_SCAN,sizeof( uint8 ), &activeScan);
    uint8 scanWhitelist = DEFAULT_DISCOVERY_WHITE_LIST;
    GAPMultiRole_SetParameter(GAPMULTIROLE_SCAN_WHITELIST,sizeof( uint8 ), &scanWhitelist);
    uint8 linkDutyCycle = DEFAULT_LINK_HIGH_DUTY_CYCLE;
    GAPMultiRole_SetParameter(GAPMULTIROLE_LINK_HIGHDUTYCYCLE,sizeof( uint8 ), &linkDutyCycle);
    uint8 linkWhitelist = DEFAULT_LINK_WHITE_LIST;
    GAPMultiRole_SetParameter(GAPMULTIROLE_LINK_WHITELIST,sizeof( uint8 ), &linkWhitelist);
    uint16 actionAfterLink = DEFAULT_ACTION_AFTER_LINK;
    GAPMultiRole_SetParameter( GAPMULTIROLE_ACTION_AFTER_LINK, sizeof( uint16 ), &actionAfterLink );
    GAP_SetParamValue( TGAP_SCAN_RSP_RSSI_MIN, ((uint16)DEFAULT_SCAN_RSP_RSSI_MIN) );

    /*
     * No hard-coded peer address: the scan callback matches the advertising
     * name PING_DEVICE_NAME and adds that device to the connect list.
     */
    LOG("multi-role as master: peer selected by advertising name\n");
}

/*
 * The AI-Thinker BLE UART service UUID is stored little-endian in the
 * GATT tables: 55 E4 05 D2 AF 9F A9 8F E5 4A 7D FE 43 53 53 55.
 * Accept the reversed order too, in case a controller reports it in string
 * order.
 */
static uint8_t ping_is_uart_service(const GATTReadGroupRsp* svc)
{
    /* 55535343-FE7D-4AE5-8FA9-9FAFD205E455 */
    static const uint8_t uuid_le[16] = {
        0x55, 0xE4, 0x05, 0xD2, 0xAF, 0x9F, 0xA9, 0x8F,
        0xE5, 0x4A, 0x7D, 0xFE, 0x43, 0x53, 0x53, 0x55
    };
    static const uint8_t uuid_be[16] = {
        0x55, 0x53, 0x53, 0x43, 0xFE, 0x7D, 0x4A, 0xE5,
        0x8F, 0xA9, 0x9F, 0xAF, 0xD2, 0x05, 0xE4, 0x55
    };

    if (svc->uuid_Len != 16)
        return 0;

    if (memcmp(svc->uuid, uuid_le, 16) == 0)
        return 1;
    if (memcmp(svc->uuid, uuid_be, 16) == 0)
        return 1;

    return 0;
}

static void multiRoleSDPCB( void* msg )
{
    GAPMultiRole_CentralSDP_t* sdp_info = (GAPMultiRole_CentralSDP_t*)msg;
    GATTReadGroupRsp* primservice;
    Characteristic* charac;
    uint16_t svc_start = 0;
    uint16_t svc_end   = 0;
    uint16_t char1     = 0;     /* peer's RX characteristic (write target) */
    uint16_t char2     = 0;     /* peer's TX characteristic (notify source) */

    primservice = sdp_info->service.PrimServ;
    while (primservice)
    {
        if (ping_is_uart_service(primservice))
        {
            svc_start = primservice->StHandle;
            svc_end   = primservice->EGHandle;
            break;
        }
        primservice = primservice->next;
    }

    if (svc_start == 0 || svc_end == 0)
    {
        LOG("[PING] UART service not found on conn %d\n", sdp_info->connHandle);
        return;
    }

    charac = sdp_info->service.Charac;
    while (charac)
    {
        /* Capture the two UART service characteristics by handle range and
           properties: Char1 is writable (write / write-no-rsp), Char2 can
           notify. */
        if (charac->charHandle >= svc_start && charac->charHandle <= svc_end)
        {
            if (charac->Properties & (GATT_PROP_WRITE | GATT_PROP_WRITE_NO_RSP))
                char1 = charac->valueHandle;

            if (charac->Properties & GATT_PROP_NOTIFY)
                char2 = charac->valueHandle;
        }

        /* Enable notifications.  This is kept for every notify
           characteristic (the MultiProfile service included); the UART TX
           characteristic is the one the ping reply arrives on. */
        if (charac->Properties & GATT_PROP_NOTIFY)
        {
            attWriteReq_t pReq;
            pReq.sig = 0;
            pReq.cmd = 0;
            pReq.handle = charac->valueHandle + 1;
            pReq.len = 2;
            pReq.value[0] = (unsigned char)(GATT_CLIENT_CFG_NOTIFY);
            pReq.value[1] = (unsigned char)(GATT_CLIENT_CFG_NOTIFY >> 8);

            bStatus_t status = GATT_WriteCharValue(sdp_info->connHandle,
                                                   &pReq, multiRole_TaskId);
            if (status != SUCCESS)
            {
                for (size_t k = 0; k < CCCD_NUM; k++)
                {
                    if (mater_write_cccd[k].wr_cccd_flag == false)
                    {
                        mater_write_cccd[k].conn_handle = sdp_info->connHandle;
                        mater_write_cccd[k].char_handle = charac->valueHandle + 1;
                        mater_write_cccd[k].wr_cccd_flag = true;
                        break;
                    }
                }
                osal_start_timerEx(multiRole_TaskId, MULTIROLE_WRCCCD_EVT, 1000);
            }
        }

        charac = charac->next;
    }

    if (char1 != 0 && char2 != 0)
    {
        LOG("[PING] UART handles: C1=%d C2=%d\n", char1, char2);
        ping_app_on_peer_ready(sdp_info->connHandle, char1, char2);
    }
    else
    {
        LOG("[PING] UART characteristics not found\n");
    }
}

static void multiRoleNotifyCB(uint16 connHandle,uint16 len,uint8* data )
{
    /* No logging here: this callback is inside the RTT measurement path. */
    ping_app_on_notify(connHandle, data, len);
}

/* Return 1 when the advertising / scan-response data contains the ping
   device name. */
static uint8_t ping_adv_has_name(const gapDeviceInfoEvent_t* pPkt)
{
    const uint8_t* p = pPkt->pEvtData;
    uint8_t left = pPkt->dataLen;

    while (p != NULL && left >= 2)
    {
        uint8_t ad_len = p[0];
        uint8_t ad_type;

        if (ad_len == 0 || (uint16_t)ad_len + 1u > left)
            break;

        ad_type = p[1];

        if ((ad_type == GAP_ADTYPE_LOCAL_NAME_COMPLETE ||
             ad_type == GAP_ADTYPE_LOCAL_NAME_SHORT) &&
            ad_len >= (PING_DEVICE_NAME_LEN + 1) &&
            memcmp(&p[2], PING_DEVICE_NAME, PING_DEVICE_NAME_LEN) == 0)
        {
            return 1;
        }

        left = (uint8_t)(left - ad_len - 1);
        p += ad_len + 1;
    }

    return 0;
}

static void multiRoleEachScanCB( gapDeviceInfoEvent_t* pPkt )
{
    extern GAPMultiRoleLinkCtrl_t* g_multiLinkInfo;
    GAPMultiRoleLinkCtrl_t* linkInfo;

    /* Radio pause (UART FW upgrade): do not queue new peers. */
    if ( s_radioPaused )
        return;

    if ( ping_app_role() != PING_ROLE_PINGER || pPkt == NULL )
        return;

    if ( !ping_adv_has_name(pPkt) )
        return;

    /* Already queued for connection (or connected)? */
    if ( multi_devInLinkList( pPkt->addr ) )
        return;

    linkInfo = g_multiLinkInfo;
    while (linkInfo)
    {
        if (osal_memcmp(linkInfo->peerDevAddr, pPkt->addr, 6))
            return;
        linkInfo = linkInfo->next;
    }

    LOG("[PING] peer found (rssi %d), connecting\n", pPkt->rssi);
    multiAddSlaveConnList( pPkt->addrType, pPkt->addr );
}

static void multiRoleScanDoneCB( void )
{
    /* Radio pause (UART FW upgrade): suppress scan-done auto re-arm */
    if ( s_radioPaused )
    {
        return;
    }

    /* The pinger stops scanning as soon as it has its single link; a stale
       scan-done event must not restart it. */
    if ( ping_app_role() != PING_ROLE_PINGER )
        return;
    if ( ping_app_is_connected() )
        return;

    muliSchedule_config( MULTI_SCH_SCAN_MODE, 0x00 );

    if(multiGetSlaveConnList() != NULL )
    {
        ///bugfix: multi add init node 2023 06 21
        uint8_t scan_node_num = 0, curr_master_conn_num = 0;
        scan_node_num = multiRole_findScanNode();
        curr_master_conn_num = multiLinkGetMasterConnNum();
        if(scan_node_num < (MAX_CONNECTION_MASTER_NUM - curr_master_conn_num))
        {
            multi_role_add_init_node();
        }
        else
        {
            restart_multi_schedule_process();
        } 
    }
    else
    {
        // 2022 02 14 Increased probability of scanning adv devices
        uint8  rand_char;
        TRNG_Rand(&rand_char,1);
        GAP_SetParamValue( TGAP_GEN_DISC_SCAN, DEFAULT_SCAN_DURATION + (rand_char&0x1F) );
        GAP_SetParamValue( TGAP_LIM_DISC_SCAN, DEFAULT_SCAN_DURATION + (rand_char&0x1F) );
        multi_role_add_scan_node();
    }
}

#endif

/*********************************************************************
*********************************************************************/
