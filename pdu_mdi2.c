/*
 * pdu_mdi2.c
 * ISO 22900-2:2009 D-PDU API Bridge — Bosch GM MDI 2 -> Scanmatik 2 Pro (SM2 Pro)
 * Target: GM Tech2Win / GDS2 over GM Class 2 (SAE J1850 VPW @ 10.4 kbps)
 *
 * Pure C (C89/MSVC compatible for legacy & modern Visual Studio, Win32 x86 DLL).
 *
 * Build (MSVC):
 *   cl /LD /MT pdu_mdi2.c /Fe:pdu_mdi2.dll Source.def advapi32.lib ole32.lib
 */

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <process.h>
#include <errno.h>

/* =========================================================================
 * Portable fixed-width types (works on VS2005/2008 through VS2022 + MinGW)
 * ========================================================================= */
#if defined(_MSC_VER) && (_MSC_VER < 1600)
typedef unsigned __int8   pdu_u8;
typedef signed __int8     pdu_s8;
typedef unsigned __int16  pdu_u16;
typedef signed __int16    pdu_s16;
typedef unsigned __int32  pdu_u32;
typedef signed __int32    pdu_s32;
typedef unsigned __int64  pdu_u64;
#else
#include <stdint.h>
typedef uint8_t   pdu_u8;
typedef int8_t    pdu_s8;
typedef uint16_t  pdu_u16;
typedef int16_t   pdu_s16;
typedef uint32_t  pdu_u32;
typedef int32_t   pdu_s32;
typedef uint64_t  pdu_u64;
#endif

static int pdu_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    int ret;
    va_list args;
    if (!buf || size == 0) return 0;
    va_start(args, fmt);
#if defined(_MSC_VER)
    ret = _vsnprintf(buf, size - 1, fmt, args);
#else
    ret = vsnprintf(buf, size - 1, fmt, args);
#endif
    va_end(args);
    buf[size - 1] = '\0';
    return ret;
}

static char *pdu_strdup(const char *s)
{
    size_t len;
    char *copy;
    if (!s) return NULL;
    len = strlen(s) + 1;
    copy = (char *)malloc(len);
    if (copy) memcpy(copy, s, len);
    return copy;
}

/* =========================================================================
 * Thread-safe buffered logging (preserves logmsg, LOG0, LOG1, TRACE)
 * Persistent FILE* avoids 200-488 ms NTFS fopen/fclose stalls during bursts!
 * ========================================================================= */
static CRITICAL_SECTION g_LogLock;
static volatile LONG    g_LogLockInit = 0;
static FILE            *g_LogFp = NULL;
static char             g_LogBuf[16384];
static DWORD            g_LastLogFlushTick = 0;

static void FlushAndCloseLogFile(void)
{
    if (g_LogLockInit) EnterCriticalSection(&g_LogLock);
    if (g_LogFp) {
        fflush(g_LogFp);
        fclose(g_LogFp);
        g_LogFp = NULL;
    }
    if (g_LogLockInit) LeaveCriticalSection(&g_LogLock);
}

static void FlushLogFileNow(void)
{
    if (g_LogLockInit) EnterCriticalSection(&g_LogLock);
    if (g_LogFp) {
        fflush(g_LogFp);
        g_LastLogFlushTick = GetTickCount();
    }
    if (g_LogLockInit) LeaveCriticalSection(&g_LogLock);
}

static void logmsg(const char *fmt, ...)
{
    SYSTEMTIME st;
    DWORD tid;
    DWORD nowTick;
    va_list args;

    if (g_LogLockInit) EnterCriticalSection(&g_LogLock);

    if (!g_LogFp) {
        CreateDirectoryA("C:\\GM", NULL);
        g_LogFp = fopen("C:\\GM\\mdi2_shim.log", "a");
        if (!g_LogFp) {
            g_LogFp = fopen("mdi2_shim.log", "a");
        }
        if (g_LogFp) {
            setvbuf(g_LogFp, g_LogBuf, _IOFBF, sizeof(g_LogBuf));
            g_LastLogFlushTick = GetTickCount();
        }
    }

    if (g_LogFp) {
        GetLocalTime(&st);
        tid = GetCurrentThreadId();
        fprintf(g_LogFp, "[%02d:%02d:%02d.%03d] [TID %lu] ",
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
            (unsigned long)tid);
        va_start(args, fmt);
        vfprintf(g_LogFp, fmt, args);
        va_end(args);
        fputc('\n', g_LogFp);

        nowTick = GetTickCount();
        if ((nowTick - g_LastLogFlushTick) >= 250UL) {
            fflush(g_LogFp);
            g_LastLogFlushTick = nowTick;
        }
    }

    if (g_LogLockInit) LeaveCriticalSection(&g_LogLock);
}

#define LOG0(msg) \
    logmsg("%s:%d " msg, __FUNCTION__, __LINE__)

#define LOG1(fmt, ...) \
    logmsg("%s:%d " fmt, __FUNCTION__, __LINE__, __VA_ARGS__)

#define TRACE() \
    logmsg("%s:%d", __FUNCTION__, __LINE__)

#define PDU_CALL __stdcall
#define PDU_API
#define UNUSED(x) (void)(x)

/* =========================================================================
 * ISO 22900-2:2009 Section 11.1.1 Abstract Basic Data Types
 * ========================================================================= */
typedef pdu_u8   UNUM8;
typedef pdu_s8   SNUM8;
typedef pdu_u16  UNUM16;
typedef pdu_s16  SNUM16;
typedef pdu_u32  UNUM32;
typedef pdu_s32  SNUM32;
typedef char     CHAR8;

typedef UNUM32   T_PDU_UINT32;
typedef UNUM8    T_PDU_UINT8;
typedef SNUM32   T_PDU_INT32;
typedef UNUM32   T_PDU_TIMESTAMP;

/* =========================================================================
 * ISO 22900-2:2009 Annex D Constants & Enumerations
 * ========================================================================= */
#define PDU_ID_UNDEF                        0xFFFFFFFEUL
#define PDU_HANDLE_UNDEF                    0xFFFFFFFFUL

/* D.1.1 Item type values (T_PDU_IT) */
typedef enum E_PDU_IT {
    PDU_IT_IO_UNUM32                = 0x1000,
    PDU_IT_IO_PROG_VOLTAGE          = 0x1001,
    PDU_IT_IO_BYTEARRAY             = 0x1002,
    PDU_IT_IO_FILTER                = 0x1003,
    PDU_IT_IO_EVENT_QUEUE_PROPERTY  = 0x1004,
    PDU_IT_RSC_STATUS               = 0x1100,
    PDU_IT_PARAM                    = 0x1200,
    PDU_IT_RESULT                   = 0x1300,
    PDU_IT_STATUS                   = 0x1301,
    PDU_IT_ERROR                    = 0x1302,
    PDU_IT_INFO                     = 0x1303,
    PDU_IT_RSC_ID                   = 0x1400,
    PDU_IT_RSC_CONFLICT             = 0x1500,
    PDU_IT_MODULE_ID                = 0x1600,
    PDU_IT_UNIQUE_RESP_ID_TABLE     = 0x1700,
    PDU_IT_DEVICE_ID                = 0x1800
} T_PDU_IT;

/* D.1.2 ComPrimitive type values (T_PDU_COPT) */
#define PDU_COPT_STARTCOMM                  0x8001UL
#define PDU_COPT_STOPCOMM                   0x8002UL
#define PDU_COPT_UPDATEPARAM                0x8003UL
#define PDU_COPT_SENDRECV                   0x8004UL
#define PDU_COPT_DELAY                      0x8005UL
#define PDU_COPT_RESTORE_PARAM              0x8006UL

/* D.1.3 Object type values (T_PDU_OBJT) */
#define PDU_OBJT_PROTOCOL                   0x8021UL
#define PDU_OBJT_BUSTYPE                    0x8022UL
#define PDU_OBJT_IO_CTRL                    0x8023UL
#define PDU_OBJT_COMPARAM                   0x8024UL
#define PDU_OBJT_PINTYPE                    0x8025UL
#define PDU_OBJT_RESOURCE                   0x8026UL

/* D.1.4 Status code values (T_PDU_STATUS) */
typedef UNUM32 T_PDU_STATUS;
#define PDU_COPST_IDLE                      0x8010UL
#define PDU_COPST_EXECUTING                 0x8011UL
#define PDU_COPST_FINISHED                  0x8012UL
#define PDU_COPST_CANCELLED                 0x8013UL
#define PDU_COPST_WAITING                   0x8014UL

#define PDU_CLLST_OFFLINE                   0x8050UL
#define PDU_CLLST_ONLINE                    0x8051UL
#define PDU_CLLST_COMM_STARTED              0x8052UL

#define PDU_MODST_READY                     0x8060UL
#define PDU_MODST_NOT_READY                 0x8061UL
#define PDU_MODST_NOT_AVAIL                 0x8062UL
#define PDU_MODST_AVAIL                     0x8063UL

/* D.1.5 Information event values (T_PDU_INFO) */
typedef UNUM32 T_PDU_INFO;
#define PDU_INFO_MODULE_LIST_CHG            0x8070UL
#define PDU_INFO_RSC_LOCK_CHG               0x8071UL
#define PDU_INFO_PHYS_COMPARAM_CHG          0x8072UL

/* D.1.6 Resource status values (bit-encoded) */
#define PDU_RSCST_AVAIL_NOT_IN_USE          0x00000000UL
#define PDU_RSCST_AVAIL_IN_USE              0x00000001UL
#define PDU_RSCST_NOT_AVAIL                 0x00000002UL
#define PDU_RSCST_LOCKED_PARAM              0x00000004UL
#define PDU_RSCST_LOCKED_TX                 0x00000008UL

/* D.1.7 Resource lock/unlock mask values (bit-encoded) */
#define PDU_LOCK_COMP_PARAM                 0x00000001UL
#define PDU_LOCK_TX_QUEUE                   0x00000002UL
#define PDU_LOCK_MASK_VALID                 0x00000003UL

/* D.1.8 Event callback data values (T_PDU_EVT_DATA) */
typedef UNUM32 T_PDU_EVT_DATA;
#define PDU_EVT_DATA_AVAILABLE              0x00000801UL
#define PDU_EVT_DATA_LOST                   0x00000802UL

/* D.1.10 IOCTL filter types (T_PDU_FILTER) */
typedef enum E_PDU_FILTER {
    PDU_FLT_PASS        = 0x00000001,
    PDU_FLT_BLOCK       = 0x00000002,
    PDU_FLT_PASS_UUDT   = 0x00000011,
    PDU_FLT_BLOCK_UUDT  = 0x00000012
} T_PDU_FILTER;

/* D.1.11 IOCTL event queue mode values (T_PDU_QUEUE_MODE) */
typedef enum E_PDU_QUEUE_MODE {
    PDU_QUE_UNLIMITED   = 0x00000000,
    PDU_QUE_LIMITED     = 0x00000001,
    PDU_QUE_CIRCULAR    = 0x00000002
} T_PDU_QUEUE_MODE;

/* D.3 Function return values (T_PDU_ERROR) */
typedef enum E_PDU_ERROR {
    PDU_STATUS_NOERROR              = 0x00000000,
    PDU_ERR_FCT_FAILED              = 0x00000001,
    PDU_ERR_RESERVED_1              = 0x00000010,
    PDU_ERR_COMM_PC_TO_VCI_FAILED   = 0x00000011,
    PDU_ERR_PDUAPI_NOT_CONSTRUCTED  = 0x00000020,
    PDU_ERR_SHARING_VIOLATION       = 0x00000021,
    PDU_ERR_RESOURCE_BUSY           = 0x00000030,
    PDU_ERR_RESOURCE_TABLE_CHANGED  = 0x00000031,
    PDU_ERR_RESOURCE_ERROR          = 0x00000032,
    PDU_ERR_CLL_NOT_CONNECTED       = 0x00000040,
    PDU_ERR_CLL_NOT_STARTED         = 0x00000041,
    PDU_ERR_INVALID_PARAMETERS      = 0x00000050,
    PDU_ERR_INVALID_HANDLE          = 0x00000060,
    PDU_ERR_VALUE_NOT_SUPPORTED     = 0x00000061,
    PDU_ERR_ID_NOT_SUPPORTED        = 0x00000062,
    PDU_ERR_COMPARAM_NOT_SUPPORTED  = 0x00000063,
    PDU_ERR_COMPARAM_LOCKED         = 0x00000064,
    PDU_ERR_TX_QUEUE_FULL           = 0x00000070,
    PDU_ERR_EVENT_QUEUE_EMPTY       = 0x00000071,
    PDU_ERR_VOLTAGE_NOT_SUPPORTED   = 0x00000080,
    PDU_ERR_MUX_RSC_NOT_SUPPORTED   = 0x00000081,
    PDU_ERR_CABLE_UNKNOWN           = 0x00000082,
    PDU_ERR_NO_CABLE_DETECTED       = 0x00000083,
    PDU_ERR_CLL_CONNECTED           = 0x00000084,
    PDU_ERR_TEMPPARAM_NOT_ALLOWED   = 0x00000090,
    PDU_ERR_RSC_LOCKED              = 0x000000A0,
    PDU_ERR_RSC_LOCKED_BY_OTHER_CLL = 0x000000A1,
    PDU_ERR_RSC_NOT_LOCKED          = 0x000000A2,
    PDU_ERR_MODULE_NOT_CONNECTED    = 0x000000A3,
    PDU_ERR_API_SW_OUT_OF_DATE      = 0x000000A4,
    PDU_ERR_MODULE_FW_OUT_OF_DATE   = 0x000000A5,
    PDU_ERR_PIN_NOT_CONNECTED       = 0x000000A6
} T_PDU_ERROR;

/* D.4 Event error codes (T_PDU_ERR_EVT) */
typedef UNUM32 T_PDU_ERR_EVT;
#define PDU_ERR_EVT_NOERROR                 0x00000000UL
#define PDU_ERR_EVT_FRAME_STRUCT            0x00000100UL
#define PDU_ERR_EVT_TX_ERROR                0x00000101UL
#define PDU_ERR_EVT_TESTER_PRESENT_ERROR    0x00000102UL
#define PDU_ERR_EVT_RX_TIMEOUT              0x00000103UL
#define PDU_ERR_EVT_RX_ERROR                0x00000104UL
#define PDU_ERR_EVT_PROT_ERR                0x00000105UL
#define PDU_ERR_EVT_LOST_COMM_TO_VCI        0x00000106UL
#define PDU_ERR_EVT_VCI_HARDWARE_FAULT      0x00000107UL
#define PDU_ERR_EVT_INIT_ERROR              0x00000108UL
#define PDU_ERR_EVT_RSC_LOCKED              0x00000109UL

/* Annex B.3.2 ComParam class (T_PDU_PC) */
typedef enum E_PDU_PC {
    PDU_PC_TIMING           = 1,
    PDU_PC_INIT             = 2,
    PDU_PC_COM              = 3,
    PDU_PC_ERRHDL           = 4,
    PDU_PC_BUSTYPE          = 5,
    PDU_PC_UNIQUE_ID        = 6,
    PDU_PC_TESTER_PRESENT   = 7
} T_PDU_PC;

/* Annex B.3.3 ComParam data type (T_PDU_PT) */
typedef enum E_PDU_PT {
    PDU_PT_UNUM8            = 0x00000101,
    PDU_PT_SNUM8            = 0x00000102,
    PDU_PT_UNUM16           = 0x00000103,
    PDU_PT_SNUM16           = 0x00000104,
    PDU_PT_UNUM32           = 0x00000105,
    PDU_PT_SNUM32           = 0x00000106,
    PDU_PT_BYTEFIELD        = 0x00000107,
    PDU_PT_STRUCTFIELD      = 0x00000108,
    PDU_PT_LONGFIELD        = 0x00000109
} T_PDU_PT;

typedef enum E_PDU_CPST {
    PDU_CPST_SESSION_TIMING = 0x00000001,
    PDU_CPST_ACCESS_TIMING  = 0x00000002
} T_PDU_CPST;

/* =========================================================================
 * MDI2.mdi Object & ComParam IDs
 * ========================================================================= */
#define MDI2_MODULE_TYPE_ID                 28UL

#define RSC_ID_J2190_ON_J1850VPW_2          395UL
#define RSC_ID_OBD2_ON_J1850VPW_2           1005UL
#define RSC_ID_OBD2DSC_ON_J1850VPW_2        1027UL

#define PROTO_ID_ISO15031_J1850VPW          13UL
#define PROTO_ID_ISOOB_J1850                14UL
#define PROTO_ID_J2190_J1850VPW             37UL

#define BUSTYPE_J1850_VPW                   11UL
#define BUSTYPE_J1850_VPW_BAUD              10400UL
#define PINTYPE_PLUS                        7UL
#define DLC_PIN_VPW                         2UL

/* ComParam IDs (exact match to MDI2.mdi) */
#define CP_Baudrate                         1UL
#define CP_J1850IFRCtrl                     12UL
#define CP_P2Min                            111UL
#define CP_P2Max                            112UL
#define CP_P2Star                           113UL
#define CP_P3Min                            114UL
#define CP_P3Max                            115UL
#define CP_P3Phys                           116UL
#define CP_CyclicRespTimeout                117UL
#define CP_Loopback                         118UL
#define CP_TransmitIndEnable                119UL
#define CP_StartMsgIndEnable                120UL
#define CP_TesterPresentHandling            121UL
#define CP_TesterPresentTime                122UL
#define CP_TesterPresentMessage             123UL
#define CP_TesterPresentAddrMode            124UL
#define CP_TesterPresentFormatCtrl          125UL
#define CP_TesterPresentReqRsp              126UL
#define CP_TesterPresentSendType            127UL
#define CP_TesterPresentExpPosResp          128UL
#define CP_TesterPresentExpNegResp          129UL
#define CP_RC21Handling                     130UL
#define CP_RC21RequestTime                  131UL
#define CP_RC21CompletionTimeout            132UL
#define CP_RC23Handling                     133UL
#define CP_RC23RequestTime                  134UL
#define CP_RC23CompletionTimeout            135UL
#define CP_HeaderFormatJ1850                136UL
#define CP_RC78Handling                     137UL
#define CP_RC78CompletionTimeout            138UL
#define CP_RCByteOffset                     139UL
#define CP_RepeatReqCountApp                140UL
#define CP_RepeatReqCountTrans              141UL
#define CP_RequestAddrMode                  142UL
#define CP_EcuRespSourceAddress             143UL
#define CP_TesterSourceAddress              144UL
#define CP_PhysReqFormatPriorityType        145UL
#define CP_PhysReqTargetAddr                146UL
#define CP_PhysRespFormatPriorityType       147UL
#define CP_FuncReqFormatPriorityType        148UL
#define CP_FuncReqTargetAddr                149UL
#define CP_FuncRespFormatPriorityType       150UL
#define CP_FuncRespTargetAddr               151UL
#define CP_EnableConcatenation              152UL
#define CP_FillerByte                       153UL
#define CP_FillerByteHandling               154UL
#define CP_FillerByteLength                 155UL
#define CP_SuspendQueueOnError              156UL
#define CP_EnablePerfTest                   157UL
#define CP_ChangeSpeedCtrl                  158UL
#define CP_ChangeSpeedRate                  159UL
#define CP_ChangeSpeedResCtrl               160UL
#define CP_ChangeSpeedTxDelay               161UL
#define CP_ChangeSpeedMessage               162UL
#define CP_TerminationType                  163UL
#define CP_ByteCountOffset                  164UL
#define CP_MessageScheduler                 165UL

/* IoCtl IDs (from MDI2.mdi & ISO 9.5) */
#define PDU_IOCTL_RESET                     1UL
#define PDU_IOCTL_CLEAR_TX_QUEUE            2UL
#define PDU_IOCTL_SUSPEND_TX_QUEUE          3UL
#define PDU_IOCTL_RESUME_TX_QUEUE           4UL
#define PDU_IOCTL_CLEAR_RX_QUEUE            5UL
#define PDU_IOCTL_READ_VBATT                6UL
#define PDU_IOCTL_SET_PROG_VOLTAGE          7UL
#define PDU_IOCTL_READ_PROG_VOLTAGE         8UL
#define PDU_IOCTL_GENERIC                   9UL
#define PDU_IOCTL_SET_BUFFER_SIZE           10UL
#define PDU_IOCTL_GET_CABLE_ID              11UL
#define PDU_IOCTL_START_MSG_FILTER          12UL
#define PDU_IOCTL_STOP_MSG_FILTER           13UL
#define PDU_IOCTL_CLEAR_MSG_FILTER          14UL
#define PDU_IOCTL_SET_EVENT_QUEUE_PROPS     15UL
#define PDU_IOCTL_SEND_BREAK                16UL
#define PDU_IOCTL_READ_IGNITION_SENSE       17UL
#define PDU_IOCTL_CLEAR_TX_PENDING          18UL

/* =========================================================================
 * ISO 22900-2:2009 Section 11.1.4 Packed API Data Structures
 * ========================================================================= */
#pragma pack(push, 1)

/* 11.1.4.2 Generic Item */
typedef struct {
    T_PDU_IT ItemType;
} PDU_ITEM;

/* 11.1.4.3 IOCTL items */
typedef struct {
    T_PDU_IT ItemType;
    void    *pData;
} PDU_DATA_ITEM;

typedef struct {
    UNUM32 ProgVoltage_mv;
    UNUM32 PinOnDLC;
} PDU_IO_PROG_VOLTAGE_DATA;

typedef struct {
    UNUM32 DataSize;
    UNUM8 *pData;
} PDU_IO_BYTEARRAY_DATA;

typedef struct {
    T_PDU_FILTER FilterType;
    UNUM32       FilterNumber;
    UNUM32       FilterCompareSize;
    UNUM8        FilterMaskMessage[12];
    UNUM8        FilterPatternMessage[12];
} PDU_IO_FILTER_DATA;

typedef struct {
    UNUM32              NumFilterEntries;
    PDU_IO_FILTER_DATA *pFilterData;
} PDU_IO_FILTER_LIST;

typedef struct {
    UNUM32           QueueSize;
    T_PDU_QUEUE_MODE QueueMode;
} PDU_IO_EVENT_QUEUE_PROPERTY_DATA;

/* 11.1.4.4 Resource status */
typedef struct {
    UNUM32 hMod;
    UNUM32 ResourceId;
    UNUM32 ResourceStatus;
} PDU_RSC_STATUS_DATA;

typedef struct {
    T_PDU_IT             ItemType;
    UNUM32               NumEntries;
    PDU_RSC_STATUS_DATA *pResourceStatusData;
} PDU_RSC_STATUS_ITEM;

/* Annex B.3.3.1 - B.3.3.3 ComParam complex field structures */
typedef struct {
    UNUM32 ParamMaxLen;
    UNUM32 ParamActLen;
    UNUM8 *pDataArray;
} PDU_PARAM_BYTEFIELD_DATA;

typedef struct {
    T_PDU_CPST ComParamStructType;
    UNUM32     ParamMaxEntries;
    UNUM32     ParamActEntries;
    void      *pStructArray;
} PDU_PARAM_STRUCTFIELD_DATA;

typedef struct {
    UNUM16 session;
    UNUM8  P2Max_high;
    UNUM8  P2Max_low;
    UNUM8  P2Star_high;
    UNUM8  P2Star_low;
} PDU_PARAM_STRUCT_SESS_TIMING;

typedef struct {
    UNUM8 P2Min;
    UNUM8 P2Max;
    UNUM8 P3Min;
    UNUM8 P3Max;
    UNUM8 P4Min;
    UNUM8 TimingSet;
} PDU_PARAM_STRUCT_ACCESS_TIMING;

typedef struct {
    UNUM32  ParamMaxLen;
    UNUM32  ParamActLen;
    UNUM32 *pDataArray;
} PDU_PARAM_LONGFIELD_DATA;

/* 11.1.4.5 ComParam item */
typedef struct {
    T_PDU_IT ItemType;
    UNUM32   ComParamId;
    T_PDU_PT ComParamDataType;
    T_PDU_PC ComParamClass;
    void    *pComParamData;
} PDU_PARAM_ITEM;

/* 11.1.4.6 Module identification */
typedef struct {
    UNUM32       ModuleTypeId;
    UNUM32       hMod;
    CHAR8       *pVendorModuleName;
    CHAR8       *pVendorAdditionalInfo;
    T_PDU_STATUS ModuleStatus;
} PDU_MODULE_DATA;

typedef struct {
    T_PDU_IT         ItemType;
    UNUM32           NumEntries;
    PDU_MODULE_DATA *pModuleData;
} PDU_MODULE_ITEM;

/* Bosch legacy device item */
typedef struct {
    UNUM32 hMod;
    UNUM32 hDev;
    UNUM32 DeviceStatus;
} PDU_DEVICE_DATA;

typedef struct {
    T_PDU_IT         ItemType;
    UNUM32           NumEntries;
    PDU_DEVICE_DATA *pDeviceData;
} PDU_DEVICE_ITEM;

#define PDU_DEVST_AVAIL 0x00000001UL

/* 11.1.4.7 Resource identification */
typedef struct {
    UNUM32  hMod;
    UNUM32  NumIds;
    UNUM32 *pResourceIdArray;
} PDU_RSC_ID_ITEM_DATA;

typedef struct {
    T_PDU_IT              ItemType;
    UNUM32                NumModules;
    PDU_RSC_ID_ITEM_DATA *pResourceIdDataArray;
} PDU_RSC_ID_ITEM;

/* 11.1.4.8 Resource data & pin data */
typedef struct {
    UNUM32 DLCPinNumber;
    UNUM32 DLCPinTypeId;
} PDU_PIN_DATA;

typedef struct {
    UNUM32        BusTypeId;
    UNUM32        ProtocolId;
    UNUM32        NumPinData;
    PDU_PIN_DATA *pDLCPinData;
} PDU_RSC_DATA;

/* 11.1.4.9 Conflicting resources */
typedef struct {
    UNUM32 hMod;
    UNUM32 ResourceId;
} PDU_RSC_CONFLICT_DATA;

typedef struct {
    T_PDU_IT               ItemType;
    UNUM32                 NumEntries;
    PDU_RSC_CONFLICT_DATA *pRscConflictData;
} PDU_RSC_CONFLICT_ITEM;

/* 11.1.4.10 Unique Response ID Table */
typedef struct {
    UNUM32          UniqueRespIdentifier;
    UNUM32          NumParamItems;
    PDU_PARAM_ITEM *pParams;
} PDU_ECU_UNIQUE_RESP_DATA;

typedef struct {
    T_PDU_IT                  ItemType;
    UNUM32                    NumEntries;
    PDU_ECU_UNIQUE_RESP_DATA *pUniqueData;
} PDU_UNIQUE_RESP_ID_TABLE_ITEM;

/* 11.1.4.13 Flag data */
typedef struct {
    UNUM32 NumFlagBytes;
    UNUM8 *pFlagData;
} PDU_FLAG_DATA;

/* 11.1.4.12 Extra result info */
typedef struct {
    UNUM32 NumHeaderBytes;
    UNUM32 NumFooterBytes;
    UNUM8 *pHeaderBytes;
    UNUM8 *pFooterBytes;
} PDU_EXTRA_INFO;

/* 11.1.4.11 Event notification & payloads */
typedef struct {
    T_PDU_INFO InfoCode;
    UNUM32     ExtraInfoData;
} PDU_INFO_DATA;

typedef struct {
    T_PDU_ERR_EVT ErrorCodeId;
    UNUM32        ExtraErrorInfoId;
} PDU_ERROR_DATA;

typedef struct {
    PDU_FLAG_DATA   RxFlag;
    UNUM32          UniqueRespIdentifier;
    UNUM32          AcceptanceId;
    PDU_FLAG_DATA   TimestampFlags;
    UNUM32          TxMsgDoneTimestamp;
    UNUM32          StartMsgTimestamp;
    PDU_EXTRA_INFO *pExtraInfo;
    UNUM32          NumDataBytes;
    UNUM8          *pDataBytes;
} PDU_RESULT_DATA;

typedef struct PDU_EVENT_ITEM {
    T_PDU_IT ItemType;
    UNUM32   hCop;
    void    *pCoPTag;
    UNUM32   Timestamp;
    void    *pData;
} PDU_EVENT_ITEM;

/* 11.1.4.14 Version data */
typedef struct {
    UNUM32 MVCI_Part1StandardVersion;
    UNUM32 MVCI_Part2StandardVersion;
    UNUM32 HwSerialNumber;
    CHAR8  HwName[64];
    UNUM32 HwVersion;
    UNUM32 HwDate;
    UNUM32 HwInterface;
    CHAR8  FwName[64];
    UNUM32 FwVersion;
    UNUM32 FwDate;
    CHAR8  VendorName[64];
    CHAR8  PDUApiSwName[64];
    UNUM32 PDUApiSwVersion;
    UNUM32 PDUApiSwDate;
} PDU_VERSION_DATA;

/* 11.1.4.18 Expected response */
typedef struct {
    UNUM32  ResponseType;
    UNUM32  AcceptanceId;
    UNUM32  NumMaskPatternBytes;
    UNUM8  *pMaskData;
    UNUM8  *pPatternData;
    UNUM32  NumUniqueRespIds;
    UNUM32 *pUniqueRespIds;
} PDU_EXP_RESP_DATA;

/* 11.1.4.17 ComPrimitive control data */
typedef struct {
    UNUM32             Time;
    SNUM32             NumSendCycles;
    SNUM32             NumReceiveCycles;
    UNUM32             TempParamUpdate;
    PDU_FLAG_DATA      TxFlag;
    UNUM32             NumPossibleExpectedResponses;
    PDU_EXP_RESP_DATA *pExpectedResponseArray;
} PDU_COP_CTRL_DATA;

#pragma pack(pop)

/* C89 compile-time ABI layout verification */
typedef char pdu_chk_filter_sz [(sizeof(PDU_IO_FILTER_DATA) == 0x24) ? 1 : -1];
typedef char pdu_chk_param_sz  [(sizeof(PDU_PARAM_ITEM)     == 0x14) ? 1 : -1];
typedef char pdu_chk_event_sz  [(sizeof(PDU_EVENT_ITEM)     == 0x14) ? 1 : -1];
typedef char pdu_chk_result_sz [(sizeof(PDU_RESULT_DATA)    == 0x2C) ? 1 : -1];
typedef char pdu_chk_extra_sz  [(sizeof(PDU_EXTRA_INFO)     == 0x10) ? 1 : -1];
typedef char pdu_chk_copctrl_sz[(sizeof(PDU_COP_CTRL_DATA)  == 0x20) ? 1 : -1];
typedef char pdu_chk_expresp_sz[(sizeof(PDU_EXP_RESP_DATA)  == 0x1C) ? 1 : -1];

/* 9.4.22 EventCallback prototype */
typedef void (PDU_CALL *CALLBACKFNC)(
    T_PDU_EVT_DATA eventType,
    UNUM32         hMod,
    UNUM32         hCLL,
    void          *pCllTag,
    void          *pAPITag);

/* =========================================================================
 * SAE J2534-1 Interface Types (for smj2534.dll)
 * ========================================================================= */
#define J2534_J1850VPW                      0x01UL
#define J2534_PASS_FILTER                   0x01UL
#define J2534_STATUS_NOERROR                0x00L
#define J2534_ERR_DEVICE_NOT_CONNECTED      0x08L
#define J2534_ERR_TIMEOUT                   0x09L
#define J2534_ERR_DEVICE_IN_USE             0x0EL
#define J2534_ERR_BUFFER_EMPTY              0x10L
#define J2534_ERR_BUFFER_OVERFLOW           0x12L
#define J2534_ERR_CHANNEL_IN_USE            0x14L
#define J2534_MAX_DATA_SIZE                 4128

#define IOCTL_GET_CONFIG                    0x01UL
#define IOCTL_SET_CONFIG                    0x02UL
#define IOCTL_READ_VBATT                    0x03UL
#define IOCTL_FIVE_BAUD_INIT                0x04UL
#define IOCTL_FAST_INIT                     0x05UL
#define IOCTL_CLEAR_TX_BUFFER               0x07UL
#define IOCTL_CLEAR_RX_BUFFER               0x08UL
#define IOCTL_CLEAR_PERIODIC_MSGS           0x09UL
#define IOCTL_CLEAR_MSG_FILTERS             0x0AUL
#define IOCTL_READ_PROG_VOLTAGE             0x0EUL

/* Note: also preserve legacy SM2 READ_VBATT fallback if 0x03 fails */
#define TX_MSG_TYPE                         0x00000001UL
#define START_OF_MSG                        0x00000002UL
#define RX_BREAK                            0x00000004UL
#define TX_INDICATION                       0x00000008UL

typedef struct {
    unsigned long ProtocolID;
    unsigned long RxStatus;
    unsigned long TxFlags;
    unsigned long Timestamp;
    unsigned long DataSize;
    unsigned long ExtraDataIndex;
    unsigned char Data[J2534_MAX_DATA_SIZE];
} PASSTHRU_MSG;

typedef long (PDU_CALL *FN_PassThruOpen)          (void *pName, unsigned long *pDeviceID);
typedef long (PDU_CALL *FN_PassThruClose)         (unsigned long DeviceID);
typedef long (PDU_CALL *FN_PassThruConnect)       (unsigned long DeviceID, unsigned long ProtocolID,
                                                   unsigned long Flags, unsigned long BaudRate,
                                                   unsigned long *pChannelID);
typedef long (PDU_CALL *FN_PassThruDisconnect)    (unsigned long ChannelID);
typedef long (PDU_CALL *FN_PassThruReadMsgs)      (unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                                   unsigned long *pNumMsgs, unsigned long Timeout);
typedef long (PDU_CALL *FN_PassThruWriteMsgs)     (unsigned long ChannelID, PASSTHRU_MSG *pMsg,
                                                   unsigned long *pNumMsgs, unsigned long Timeout);
typedef long (PDU_CALL *FN_PassThruStartMsgFilter)(unsigned long ChannelID, unsigned long FilterType,
                                                   PASSTHRU_MSG *pMask, PASSTHRU_MSG *pPattern,
                                                   PASSTHRU_MSG *pFlowCtrl, unsigned long *pMsgID);
typedef long (PDU_CALL *FN_PassThruStopMsgFilter) (unsigned long ChannelID, unsigned long MsgID);
typedef long (PDU_CALL *FN_PassThruIoctl)         (unsigned long ChannelID, unsigned long IoctlID,
                                                   void *pInput, void *pOutput);
typedef long (PDU_CALL *FN_PassThruGetLastError)  (char *pErrorDescription);

/* Forward declaration for deep item cleanup */
PDU_API T_PDU_ERROR PDU_CALL PDUDestroyItem(PDU_ITEM *pItem);
static void DestroyItemInternal(PDU_ITEM *pItem);

/* =========================================================================
 * Microsecond Hardware Clock Helper (9.4.31 PDUGetTimestamp)
 * ========================================================================= */
static LARGE_INTEGER g_QpcFreq;
static LARGE_INTEGER g_QpcBase;
static int           g_QpcInit = 0;

static void Timestamp_Init(void)
{
    if (!QueryPerformanceFrequency(&g_QpcFreq) || g_QpcFreq.QuadPart == 0) {
        g_QpcFreq.QuadPart = 1000;
    }
    QueryPerformanceCounter(&g_QpcBase);
    g_QpcInit = 1;
}

static void Timestamp_Reset(void)
{
    QueryPerformanceCounter(&g_QpcBase);
}

static pdu_u64 GetTimestampUs64(void)
{
    LARGE_INTEGER now;
    pdu_u64 delta;
    if (!g_QpcInit) Timestamp_Init();
    if (!QueryPerformanceCounter(&now)) {
        return (pdu_u64)GetTickCount() * ((pdu_u64)1000);
    }
    delta = (pdu_u64)(now.QuadPart - g_QpcBase.QuadPart);
    return (delta * ((pdu_u64)1000000)) / (pdu_u64)g_QpcFreq.QuadPart;
}

static UNUM32 GetTimestampUs(void)
{
    return (UNUM32)(GetTimestampUs64() & 0xFFFFFFFFUL);
}

/* =========================================================================
 * Dynamic Event Queue (Supports Unlimited, Limited, Circular + Edge Trigger)
 * ========================================================================= */
typedef struct EvtNode {
    PDU_EVENT_ITEM *ev;
    struct EvtNode *next;
} EvtNode;

typedef struct {
    EvtNode          *head;
    EvtNode          *tail;
    UNUM32            count;
    UNUM32            maxSize;
    T_PDU_QUEUE_MODE  mode;
    CRITICAL_SECTION  lock;
    int               initialized;
} EventQueue;

static void evq_init(EventQueue *q)
{
    q->head = NULL;
    q->tail = NULL;
    q->count = 0;
    q->maxSize = 10000;
    q->mode = PDU_QUE_UNLIMITED;
    InitializeCriticalSection(&q->lock);
    q->initialized = 1;
}

static void evq_clear(EventQueue *q)
{
    EvtNode *cur;
    EvtNode *nxt;
    if (!q || !q->initialized) return;
    EnterCriticalSection(&q->lock);
    cur = q->head;
    q->head = NULL;
    q->tail = NULL;
    q->count = 0;
    LeaveCriticalSection(&q->lock);

    while (cur) {
        nxt = cur->next;
        if (cur->ev) DestroyItemInternal((PDU_ITEM *)cur->ev);
        free(cur);
        cur = nxt;
    }
}

static void evq_destroy(EventQueue *q)
{
    if (!q || !q->initialized) return;
    evq_clear(q);
    DeleteCriticalSection(&q->lock);
    q->initialized = 0;
}

/*
 * Pushes an event item onto q.
 * Sets *pWasEmpty = 1 if queue transitioned empty -> non-empty (9.4.22 NOTE 1).
 * Sets *pDataLost = 1 if queue overflowed in Limited/Circular mode (9.5.16).
 * Returns 1 if item is stored, 0 if discarded (caller frees ev if 0).
 */
static int evq_push_ex(EventQueue *q, PDU_EVENT_ITEM *ev, int *pWasEmpty, int *pDataLost)
{
    EvtNode *node;
    PDU_EVENT_ITEM *dropped = NULL;

    if (pWasEmpty) *pWasEmpty = 0;
    if (pDataLost) *pDataLost = 0;
    if (!q || !q->initialized || !ev) return 0;

    node = (EvtNode *)calloc(1, sizeof(EvtNode));
    if (!node) return 0;
    node->ev = ev;

    EnterCriticalSection(&q->lock);
    if (q->mode != PDU_QUE_UNLIMITED && q->maxSize > 0 && q->count >= q->maxSize) {
        if (pDataLost) *pDataLost = 1;
        if (q->mode == PDU_QUE_LIMITED) {
            LeaveCriticalSection(&q->lock);
            free(node);
            return 0;
        }
        /* PDU_QUE_CIRCULAR: drop oldest */
        if (q->head) {
            EvtNode *old = q->head;
            q->head = old->next;
            if (!q->head) q->tail = NULL;
            q->count--;
            dropped = old->ev;
            free(old);
        }
    }

    if (q->count == 0) {
        if (pWasEmpty) *pWasEmpty = 1;
        q->head = node;
        q->tail = node;
    } else {
        q->tail->next = node;
        q->tail = node;
    }
    q->count++;
    LeaveCriticalSection(&q->lock);

    if (dropped) {
        DestroyItemInternal((PDU_ITEM *)dropped);
    }
    return 1;
}

static PDU_EVENT_ITEM *evq_pop(EventQueue *q)
{
    PDU_EVENT_ITEM *ev = NULL;
    EvtNode *node;
    if (!q || !q->initialized) return NULL;

    EnterCriticalSection(&q->lock);
    node = q->head;
    if (node) {
        q->head = node->next;
        if (!q->head) q->tail = NULL;
        q->count--;
        ev = node->ev;
    }
    LeaveCriticalSection(&q->lock);

    if (node) free(node);
    return ev;
}

static int evq_is_empty(EventQueue *q)
{
    int empty;
    if (!q || !q->initialized) return 1;
    EnterCriticalSection(&q->lock);
    empty = (q->count == 0);
    LeaveCriticalSection(&q->lock);
    return empty;
}

/* =========================================================================
 * Static MDF Catalog (strictly matching MDI2.mdi)
 * ========================================================================= */
typedef struct {
    UNUM32      ResourceId;
    UNUM32      ProtocolId;
    UNUM32      BusTypeId;
    UNUM32      DLCPinNumber;
    UNUM32      DLCPinTypeId;
    const char *ShortName;
} MDF_RESOURCE_DEF;

static const MDF_RESOURCE_DEF g_Resources[] = {
    { RSC_ID_J2190_ON_J1850VPW_2,   PROTO_ID_J2190_J1850VPW,    BUSTYPE_J1850_VPW, DLC_PIN_VPW, PINTYPE_PLUS, "RSC_ID_J2190_ON_J1850VPW_2" },
    { RSC_ID_OBD2_ON_J1850VPW_2,    PROTO_ID_ISO15031_J1850VPW, BUSTYPE_J1850_VPW, DLC_PIN_VPW, PINTYPE_PLUS, "RSC_ID_OBD2_ON_J1850VPW_2" },
    { RSC_ID_OBD2DSC_ON_J1850VPW_2, PROTO_ID_ISOOB_J1850,       BUSTYPE_J1850_VPW, DLC_PIN_VPW, PINTYPE_PLUS, "RSC_ID_OBD2DSC_ON_J1850VPW_2" }
};
#define NUM_RESOURCES 3

typedef struct {
    UNUM32      ComParamId;
    const char *ShortName;
    const char *AltShortName;
    T_PDU_PT    DataType;
    T_PDU_PC    ParamClass;
    UNUM32      DefaultU32;
    UNUM32      ByteMaxLen;
    UNUM32      ByteActLen;
    UNUM8       DefaultByte0;
} MDF_COMPARAM_DEF;

static const MDF_COMPARAM_DEF g_ComParamDefs[] = {
    /* BusType physical ComParams (PDU_PC_BUSTYPE = 5) */
    { CP_Baudrate,                    "CP_Baudrate",                  NULL,                             PDU_PT_UNUM32,    PDU_PC_BUSTYPE,        10400UL,    0, 0, 0 },
    { CP_J1850IFRCtrl,                "CP_J1850IFRCtrl",              NULL,                             PDU_PT_UNUM32,    PDU_PC_BUSTYPE,        0UL,        0, 0, 0 },
    { CP_Loopback,                    "CP_Loopback",                  NULL,                             PDU_PT_UNUM32,    PDU_PC_BUSTYPE,        0UL,        0, 0, 0 },
    { CP_TransmitIndEnable,           "CP_TransmitIndEnable",         NULL,                             PDU_PT_UNUM32,    PDU_PC_BUSTYPE,        0UL,        0, 0, 0 },
    { CP_StartMsgIndEnable,           "CP_StartMsgIndEnable",         NULL,                             PDU_PT_UNUM32,    PDU_PC_BUSTYPE,        0UL,        0, 0, 0 },
    { CP_TerminationType,             "CP_TerminationType",           NULL,                             PDU_PT_UNUM32,    PDU_PC_BUSTYPE,        0UL,        0, 0, 0 },

    /* Timing ComParams (PDU_PC_TIMING = 1) */
    { CP_P2Min,                       "CP_P2Min",                     NULL,                             PDU_PT_UNUM32,    PDU_PC_TIMING,         0UL,        0, 0, 0 },
    { CP_P2Max,                       "CP_P2Max",                     NULL,                             PDU_PT_UNUM32,    PDU_PC_TIMING,         100000UL,   0, 0, 0 },
    { CP_P2Star,                      "CP_P2Star",                    NULL,                             PDU_PT_UNUM32,    PDU_PC_TIMING,         5000000UL,  0, 0, 0 },
    { CP_P3Min,                       "CP_P3Min",                     NULL,                             PDU_PT_UNUM32,    PDU_PC_TIMING,         55000UL,    0, 0, 0 },
    { CP_P3Max,                       "CP_P3Max",                     NULL,                             PDU_PT_UNUM32,    PDU_PC_TIMING,         5000000UL,  0, 0, 0 },
    { CP_P3Phys,                      "CP_P3Phys",                    NULL,                             PDU_PT_UNUM32,    PDU_PC_TIMING,         55000UL,    0, 0, 0 },
    { CP_CyclicRespTimeout,           "CP_CyclicRespTimeout",         NULL,                             PDU_PT_UNUM32,    PDU_PC_TIMING,         0UL,        0, 0, 0 },

    /* Tester Present ComParams (PDU_PC_TESTER_PRESENT = 7) */
    { CP_TesterPresentHandling,       "CP_TesterPresentHandling",     NULL,                             PDU_PT_UNUM32,    PDU_PC_TESTER_PRESENT, 0UL,        0, 0, 0 },
    { CP_TesterPresentTime,           "CP_TesterPresentTime",         NULL,                             PDU_PT_UNUM32,    PDU_PC_TESTER_PRESENT, 3000000UL,  0, 0, 0 },
    { CP_TesterPresentMessage,        "CP_TesterPresentMessage",      NULL,                             PDU_PT_BYTEFIELD, PDU_PC_TESTER_PRESENT, 0UL,       12, 1, 0x3F },
    { CP_TesterPresentAddrMode,       "CP_TesterPresentAddrMode",     NULL,                             PDU_PT_UNUM32,    PDU_PC_TESTER_PRESENT, 0UL,        0, 0, 0 },
    { CP_TesterPresentFormatCtrl,     "CP_TesterPresentFormatCtrl",   NULL,                             PDU_PT_UNUM32,    PDU_PC_TESTER_PRESENT, 0UL,        0, 0, 0 },
    { CP_TesterPresentReqRsp,         "CP_TesterPresentReqRsp",       NULL,                             PDU_PT_UNUM32,    PDU_PC_TESTER_PRESENT, 0UL,        0, 0, 0 },
    { CP_TesterPresentSendType,       "CP_TesterPresentSendType",     NULL,                             PDU_PT_UNUM32,    PDU_PC_TESTER_PRESENT, 0UL,        0, 0, 0 },
    { CP_TesterPresentExpPosResp,     "CP_TesterPresentExpPosResp",   NULL,                             PDU_PT_BYTEFIELD, PDU_PC_TESTER_PRESENT, 0UL,       12, 0, 0 },
    { CP_TesterPresentExpNegResp,     "CP_TesterPresentExpNegResp",   NULL,                             PDU_PT_BYTEFIELD, PDU_PC_TESTER_PRESENT, 0UL,       12, 0, 0 },

    /* Error Handling ComParams (PDU_PC_ERRHDL = 4) */
    { CP_RC21Handling,                "CP_RC21Handling",              NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         0UL,        0, 0, 0 },
    { CP_RC21RequestTime,             "CP_RC21RequestTime",           NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         0UL,        0, 0, 0 },
    { CP_RC21CompletionTimeout,       "CP_RC21CompletionTimeout",     NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         25000000UL, 0, 0, 0 },
    { CP_RC23Handling,                "CP_RC23Handling",              NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         0UL,        0, 0, 0 },
    { CP_RC23RequestTime,             "CP_RC23RequestTime",           NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         1000000UL,  0, 0, 0 },
    { CP_RC23CompletionTimeout,       "CP_RC23CompletionTimeout",     NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         25000000UL, 0, 0, 0 },
    { CP_RC78Handling,                "CP_RC78Handling",              NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         0UL,        0, 0, 0 },
    { CP_RC78CompletionTimeout,       "CP_RC78CompletionTimeout",     NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         25000000UL, 0, 0, 0 },
    { CP_RCByteOffset,                "CP_RCByteOffset",              NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         0xFFFFFFFFUL,0,0, 0 },
    { CP_RepeatReqCountApp,           "CP_RepeatReqCountApp",         NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         0UL,        0, 0, 0 },
    { CP_RepeatReqCountTrans,         "CP_RepeatReqCountTrans",       NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         0UL,        0, 0, 0 },
    { CP_SuspendQueueOnError,         "CP_SuspendQueueOnError",       NULL,                             PDU_PT_UNUM32,    PDU_PC_ERRHDL,         0UL,        0, 0, 0 },

    /* General ECU Communication ComParams (PDU_PC_COM = 3) */
    { CP_HeaderFormatJ1850,           "CP_HeaderFormatJ1850",         NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            3UL,        0, 0, 0 },
    { CP_RequestAddrMode,             "CP_RequestAddrMode",           NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            2UL,        0, 0, 0 },
    { CP_TesterSourceAddress,         "CP_TesterSourceAddr",          "CP_TesterSourceAddress",         PDU_PT_UNUM32,    PDU_PC_COM,            0xF1UL,     0, 0, 0 },
    { CP_PhysReqFormatPriorityType,   "CP_PhysReqFormatPrioType",     "CP_PhysReqFormatPriorityType",   PDU_PT_UNUM32,    PDU_PC_COM,            0x6CUL,     0, 0, 0 },
    { CP_PhysReqTargetAddr,           "CP_PhysReqTargetAddr",         NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0x10UL,     0, 0, 0 },
    { CP_FuncReqFormatPriorityType,   "CP_FuncReqFormatPrioType",     "CP_FuncReqFormatPriorityType",   PDU_PT_UNUM32,    PDU_PC_COM,            0x68UL,     0, 0, 0 },
    { CP_FuncReqTargetAddr,           "CP_FuncReqTargetAddr",         NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0x6AUL,     0, 0, 0 },
    { CP_EnableConcatenation,         "CP_EnableConcatenation",       NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },
    { CP_FillerByte,                  "CP_FillerByte",                NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },
    { CP_FillerByteHandling,          "CP_FillerByteHandling",        NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },
    { CP_FillerByteLength,            "CP_FillerByteLength",          NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },
    { CP_EnablePerfTest,              "CP_EnablePerfTest",            NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },
    { CP_ChangeSpeedCtrl,             "CP_ChangeSpeedCtrl",           NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },
    { CP_ChangeSpeedRate,             "CP_ChangeSpeedRate",           NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },
    { CP_ChangeSpeedResCtrl,          "CP_ChangeSpeedResCtrl",        NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },
    { CP_ChangeSpeedTxDelay,          "CP_ChangeSpeedTxDelay",        NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },
    { CP_ChangeSpeedMessage,          "CP_ChangeSpeedMessage",        NULL,                             PDU_PT_BYTEFIELD, PDU_PC_COM,            0UL,       12, 0, 0 },
    { CP_ByteCountOffset,             "CP_ByteCountOffset",           NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },
    { CP_MessageScheduler,            "CP_MessageScheduler",          NULL,                             PDU_PT_UNUM32,    PDU_PC_COM,            0UL,        0, 0, 0 },

    /* Unique Response ID ComParams (Table 67 — PDU_PC_UNIQUE_ID = 6) */
    { CP_EcuRespSourceAddress,        "CP_EcuRespSourceAddr",         "CP_EcuRespSourceAddress",        PDU_PT_UNUM32,    PDU_PC_UNIQUE_ID,      0x10UL,     0, 0, 0 },
    { CP_PhysRespFormatPriorityType,  "CP_PhysRespFormatPrioType",    "CP_PhysRespFormatPriorityType",  PDU_PT_UNUM32,    PDU_PC_UNIQUE_ID,      0x6CUL,     0, 0, 0 },
    { CP_FuncRespFormatPriorityType,  "CP_FuncRespFormatPrioType",    "CP_FuncRespFormatPriorityType",  PDU_PT_UNUM32,    PDU_PC_UNIQUE_ID,      0x48UL,     0, 0, 0 },
    { CP_FuncRespTargetAddr,          "CP_FuncRespTargetAddr",        NULL,                             PDU_PT_UNUM32,    PDU_PC_UNIQUE_ID,      0x6BUL,     0, 0, 0 },

    /* Full GM MDI2 ComParam catalog required by Tech2Win GM-device verification (mdi2_shim.log lines 88-205) */
    { 0x3001UL, "CP_5BaudAddressPhys",          NULL, PDU_PT_UNUM32, PDU_PC_INIT,    0UL, 0, 0, 0 },
    { 0x3002UL, "CP_5BaudMode",                 NULL, PDU_PT_UNUM32, PDU_PC_INIT,    0UL, 0, 0, 0 },
    { 0x3003UL, "CP_As",                        NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  25000UL, 0, 0, 0 },
    { 0x3004UL, "CP_Bs",                        NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  75000UL, 0, 0, 0 },
    { 0x3005UL, "CP_HeaderFormatKW",            NULL, PDU_PT_UNUM32, PDU_PC_COM,     0UL, 0, 0, 0 },
    { 0x3006UL, "CP_InitializationSettings",    NULL, PDU_PT_UNUM32, PDU_PC_INIT,    0UL, 0, 0, 0 },
    { 0x3007UL, "CP_P4Max",                     NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  20000UL, 0, 0, 0 },
    { 0x3008UL, "CP_P4Min",                     NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  5000UL,  0, 0, 0 },
    { 0x3009UL, "CP_TIdle",                     NULL, PDU_PT_UNUM32, PDU_PC_INIT,    300000UL, 0, 0, 0 },
    { 0x300AUL, "CP_TInil",                     NULL, PDU_PT_UNUM32, PDU_PC_INIT,    25000UL, 0, 0, 0 },
    { 0x300BUL, "CP_TWup",                      NULL, PDU_PT_UNUM32, PDU_PC_INIT,    50000UL, 0, 0, 0 },
    { 0x300CUL, "CP_W1Max",                     NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  300000UL, 0, 0, 0 },
    { 0x300DUL, "CP_W1Min",                     NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  60000UL, 0, 0, 0 },
    { 0x300EUL, "CP_W2Max",                     NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  20000UL, 0, 0, 0 },
    { 0x300FUL, "CP_W2Min",                     NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  5000UL,  0, 0, 0 },
    { 0x3010UL, "CP_W3Max",                     NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  20000UL, 0, 0, 0 },
    { 0x3011UL, "CP_W3Min",                     NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  0UL, 0, 0, 0 },
    { 0x3012UL, "CP_W4Max",                     NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  50000UL, 0, 0, 0 },
    { 0x3013UL, "CP_W4Min",                     NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  25000UL, 0, 0, 0 },
    { 0x3014UL, "CP_BitSamplePoint",            NULL, PDU_PT_UNUM32, PDU_PC_BUSTYPE, 80UL, 0, 0, 0 },
    { 0x3015UL, "CP_SamplesPerBit",             NULL, PDU_PT_UNUM32, PDU_PC_BUSTYPE, 0UL, 0, 0, 0 },
    { 0x3016UL, "CP_SyncJumpWidth",             NULL, PDU_PT_UNUM32, PDU_PC_BUSTYPE, 15UL, 0, 0, 0 },
    { 0x3017UL, "CP_K_L_LineInit",              NULL, PDU_PT_UNUM32, PDU_PC_INIT,    0UL, 0, 0, 0 },
    { 0x3018UL, "CP_CanFillerByte",             NULL, PDU_PT_UNUM32, PDU_PC_COM,       0UL, 0, 0, 0 },
    { 0x3019UL, "CP_CanFillerByteHandling",     NULL, PDU_PT_UNUM32, PDU_PC_COM,       0UL, 0, 0, 0 },
    { 0x301AUL, "CP_CanPhysReqExtAddr",         NULL, PDU_PT_UNUM32, PDU_PC_UNIQUE_ID, 0UL, 0, 0, 0 },
    { 0x301BUL, "CP_CanPhysReqFormat",          NULL, PDU_PT_UNUM32, PDU_PC_UNIQUE_ID, 0UL, 0, 0, 0 },
    { 0x301CUL, "CP_CanPhysReqId",              NULL, PDU_PT_UNUM32, PDU_PC_UNIQUE_ID, 0UL, 0, 0, 0 },
    { 0x301DUL, "CP_CanRespUSDTExtAddr",        NULL, PDU_PT_UNUM32, PDU_PC_UNIQUE_ID, 0UL, 0, 0, 0 },
    { 0x301EUL, "CP_CanRespUSDTFormat",         NULL, PDU_PT_UNUM32, PDU_PC_UNIQUE_ID, 0UL, 0, 0, 0 },
    { 0x301FUL, "CP_CanRespUSDTId",             NULL, PDU_PT_UNUM32, PDU_PC_UNIQUE_ID, 0UL, 0, 0, 0 },
    { 0x3020UL, "CP_CanRespUUDTExtAddr",        NULL, PDU_PT_UNUM32, PDU_PC_UNIQUE_ID, 0UL, 0, 0, 0 },
    { 0x3021UL, "CP_CanRespUUDTFormat",         NULL, PDU_PT_UNUM32, PDU_PC_UNIQUE_ID, 0UL, 0, 0, 0 },
    { 0x3022UL, "CP_CanRespUUDTId",             NULL, PDU_PT_UNUM32, PDU_PC_UNIQUE_ID, 0UL, 0, 0, 0 },
    { 0x3023UL, "CP_P3Min_J2740",               NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  0UL, 0, 0, 0 },
    { 0x3024UL, "CP_SetPollResponse",           NULL, PDU_PT_UNUM32, PDU_PC_COM,     0UL, 0, 0, 0 },
    { 0x3025UL, "CP_SetRelinquishMastership",   NULL, PDU_PT_UNUM32, PDU_PC_COM,     0UL, 0, 0, 0 },
    { 0x3026UL, "CP_SwCan_HighVoltage",         NULL, PDU_PT_UNUM32, PDU_PC_BUSTYPE, 0UL, 0, 0, 0 },
    { 0x3027UL, "CP_Cr",                        NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  150000UL, 0, 0, 0 },
    { 0x3028UL, "CP_Cs",                        NULL, PDU_PT_UNUM32, PDU_PC_TIMING,  0UL, 0, 0, 0 },
    { 0x3029UL, "CP_5BaudInitBaudrate",         NULL, PDU_PT_UNUM32, PDU_PC_INIT,    5UL, 0, 0, 0 },
    { 0x302AUL, "CP_5BaudCommBaudrateOverride", NULL, PDU_PT_UNUM32, PDU_PC_INIT,    0UL, 0, 0, 0 },
    { 0x302BUL, "CP_BecomeMaster",              NULL, PDU_PT_UNUM32, PDU_PC_COM,     0UL, 0, 0, 0 },
    { 0x302CUL, "CP_BecomeSlave",               NULL, PDU_PT_UNUM32, PDU_PC_COM,     0UL, 0, 0, 0 },
    { 0x3FFFUL, "CP_GM_GenericFallback",        NULL, PDU_PT_UNUM32, PDU_PC_COM,     0UL, 0, 0, 0 }
};
#define NUM_COMPARAM_DEFS (sizeof(g_ComParamDefs) / sizeof(g_ComParamDefs[0]))

static const MDF_COMPARAM_DEF *FindComParamDef(UNUM32 paramId)
{
    size_t i;
    for (i = 0; i < NUM_COMPARAM_DEFS; i++) {
        if (g_ComParamDefs[i].ComParamId == paramId) {
            return &g_ComParamDefs[i];
        }
    }
    return NULL;
}

static int IsUridParamId(UNUM32 paramId)
{
    return (paramId == CP_EcuRespSourceAddress ||
            paramId == CP_PhysRespFormatPriorityType ||
            paramId == CP_FuncRespFormatPriorityType ||
            paramId == CP_FuncRespTargetAddr ||
            (paramId >= 0x301AUL && paramId <= 0x3022UL));
}

/* =========================================================================
 * Internal ComParam, URID & ComPrimitive State Structures
 * ========================================================================= */
#define MAX_CONNECTIONS       16
#define MAX_COPS_PER_CLL      32
#define FINISHED_COP_RING_SZ  1024

typedef struct {
    PDU_PARAM_ITEM Items[NUM_COMPARAM_DEFS];
} CP_BUFFER;

typedef struct {
    UNUM32 P2MaxUs;
    UNUM32 P3MinUs;
    UNUM32 CyclicRespTimeoutUs;
    UNUM32 HeaderFormatJ1850;
    UNUM32 RequestAddrMode;
    UNUM8  TesterSrcAddr;
    UNUM8  PhysReqHdr;
    UNUM8  PhysReqTgt;
    UNUM8  FuncReqHdr;
    UNUM8  FuncReqTgt;
    UNUM32 Loopback;
    UNUM32 TransmitIndEnable;
} CP_SNAPSHOT;

typedef struct {
    UNUM32 UniqueRespIdentifier;
    UNUM8  FuncRespHdr;
    UNUM8  FuncRespTgt;
    UNUM8  PhysRespHdr;
    UNUM8  EcuSrcAddr;
    int    HasFuncHdr;
    int    HasFuncTgt;
    int    HasPhysHdr;
    int    HasSrcAddr;
    int    IsCatchAll;
} VPW_URID_ENTRY;

typedef struct {
    UNUM32          NumEntries;
    VPW_URID_ENTRY *pEntries;
} VPW_URID_TABLE;

typedef struct {
    int                InUse;
    UNUM32             hCoP;
    UNUM32             CoPType;
    T_PDU_STATUS       State;
    void              *pCoPTag;

    UNUM32             CoPDataSize;
    UNUM8             *pCoPData;

    UNUM32             TimeMs;
    SNUM32             NumSendCycles;
    SNUM32             NumReceiveCycles;
    UNUM32             TempParamUpdate;
    UNUM8              TxFlagBytes[4];
    int                EnableExtraInfo;

    UNUM32             NumExpResp;
    PDU_EXP_RESP_DATA *pExpResp;

    CP_SNAPSHOT        Snap;

    SNUM32             SendCyclesDone;
    SNUM32             RecvCount;
    int                WaitingForRx;
    int                InRecvOnlyMode;
    pdu_u64            RxDeadlineUs;
    pdu_u64            NextActionUs;
    UNUM32             TxMsgDoneTimestampUs;

    /* Annex I.1.4 SAE J1850 VPW RC23 / RC21 & functional ECU deduplication */
    int                Rc23WaitingReReq;
    int                HasRc23Start;
    pdu_u64            Rc23FirstNegUs;
    UNUM8              Rc23NegEcus[16];
    UNUM32             Rc23NegCount;
    UNUM8              FuncPosEcus[16];
    UNUM32             FuncPosCount;
    int                Rc21WaitingReReq;
    int                HasRc21Start;
    pdu_u64            Rc21FirstNegUs;
} COP_SLOT;

typedef struct {
    UNUM32       hCoP;
    T_PDU_STATUS FinalState;
} FINISHED_COP_INFO;

typedef struct {
    int                            InUse;
    UNUM32                         hCLL;
    UNUM32                         hMod;
    UNUM32                         ResourceId;
    UNUM32                         ProtocolId;
    UNUM32                         BusTypeId;
    void                          *pCllTag;

    int                            RawMode;
    int                            ChecksumMode;
    int                            SuppressExecuting;

    T_PDU_STATUS                   CllState;
    CALLBACKFNC                    EventCallback;
    EventQueue                     EvtQ;
    UNUM32                         MaxRxBufferSize;

    /* Last error tracking (9.4.7 PDUGetLastError) */
    T_PDU_ERR_EVT                  LastErrorCode;
    UNUM32                         LastErrorCoP;
    UNUM32                         LastErrorTimestamp;
    UNUM32                         LastErrorExtra;

    /* ComParam Working & Active buffers (9.4.15 Table 24) */
    CP_BUFFER                      WorkingCP;
    CP_BUFFER                      ActiveCP;

    /* Unique Response ID Working & Active tables (9.4.27 - 9.4.28) */
    PDU_UNIQUE_RESP_ID_TABLE_ITEM *pWorkingURID;
    int                            URIDSetByApp;
    VPW_URID_TABLE                 ActiveURID;

    /* Message filtering (9.5.13 - 9.5.15) */
    PDU_IO_FILTER_LIST            *pActiveFilters;
    int                            FilterOverrideByIoCtl;

    /* Queue &Tester Present state */
    int                            TxQueueSuspended;
    UNUM32                         LockMaskHeld;
    pdu_u64                        NextTesterPresentUs;
    UNUM32                         TxCount;
    UNUM8                          LastTxHdr;
    UNUM8                          LastTxDst;
    UNUM8                          LastTxSid;
    pdu_u64                        LastTxUs;

    /* Multi-CoP slots (finished history is tracked globally in g.FinishedRing) */
    COP_SLOT                       CoPs[MAX_COPS_PER_CLL];
} PDU_CONN_STATE;

static struct {
    int                        Constructed;
    CRITICAL_SECTION           GlobalLock;
    int                        GlobalLockInit;

    void                      *pAPITag;
    char                       OptionStr[256];
    char                       DllPath[MAX_PATH];
    char                       MdiPath[MAX_PATH];
    HANDLE                     hIdentMutex;

    /* Module 1 state */
    int                        NumModules;
    UNUM32                     ModuleHandle;
    T_PDU_STATUS               ModuleStatus;
    T_PDU_ERR_EVT              ModLastError;
    UNUM32                     ModLastErrorTimestamp;
    UNUM32                     ModLastErrorExtra;

    /* Event queues & callbacks (9.4.21 - 9.4.22) */
    EventQueue                 SystemEvtQ;
    EventQueue                 ModuleEvtQ;
    CALLBACKFNC                SystemCallback;
    CALLBACKFNC                ModuleCallback;

    /* Shared physical J2534 device & VPW channel */
    HMODULE                    hJ2534Dll;
    int                        DeviceOpen;
    unsigned long              J2534DeviceID;
    int                        VpwChannelOpen;
    unsigned long              VpwChannelID;
    unsigned long              VpwPassAllFilterID;
    int                        VpwOnlineCount;
    UNUM32                     PhysBaudrate;
    UNUM32                     PhysIFRCtrl;
    UNUM32                     PhysLoopback;
    UNUM32                     PhysTransmitInd;
    UNUM32                     PhysStartMsgInd;
    UNUM32                     PhysTermination;

    /* Resource locks (9.4.13 - 9.4.14) */
    UNUM32                     LockedParamCLL;
    UNUM32                     LockedTxCLL;

    /* J2534 function pointers */
    FN_PassThruOpen            pfOpen;
    FN_PassThruClose           pfClose;
    FN_PassThruConnect         pfConnect;
    FN_PassThruDisconnect      pfDisconnect;
    FN_PassThruReadMsgs        pfReadMsgs;
    FN_PassThruWriteMsgs       pfWriteMsgs;
    FN_PassThruStartMsgFilter  pfStartFilter;
    FN_PassThruStopMsgFilter   pfStopFilter;
    FN_PassThruIoctl           pfIoctl;
    FN_PassThruGetLastError    pfGetLastError;

    /* Background RX & CoP timer worker threads */
    HANDLE                     hRxThread;
    HANDLE                     hRxWakeEvent;
    volatile int               RxThreadRun;
    pdu_u64                    LastVpwTxDoneUs;
    HANDLE                     hWorkerThread;
    HANDLE                     hWorkerWakeEvent;
    volatile int               WorkerThreadRun;

    UNUM32                     NextCoPHandle;
    FINISHED_COP_INFO          FinishedRing[FINISHED_COP_RING_SZ];
    UNUM32                     FinishedRingIdx;
    PDU_CONN_STATE             Connections[MAX_CONNECTIONS];
} g;

/* =========================================================================
 * Pending Callback Notification Helper (ALWAYS invoke outside GlobalLock!)
 * ========================================================================= */
typedef struct {
    CALLBACKFNC    cb;
    T_PDU_EVT_DATA evtType;
    UNUM32         hMod;
    UNUM32         hCLL;
    void          *pCllTag;
    void          *pAPITag;
} PENDING_CB;

#define MAX_PENDING_CBS 32
typedef struct {
    PENDING_CB list[MAX_PENDING_CBS];
    int        count;
} CB_BATCH;

static void cb_batch_init(CB_BATCH *b)
{
    b->count = 0;
}

static void cb_batch_add(CB_BATCH *b, CALLBACKFNC cb, T_PDU_EVT_DATA evtType,
                         UNUM32 hMod, UNUM32 hCLL, void *pCllTag, void *pAPITag)
{
    if (!b || !cb || b->count >= MAX_PENDING_CBS) return;
    b->list[b->count].cb = cb;
    b->list[b->count].evtType = evtType;
    b->list[b->count].hMod = hMod;
    b->list[b->count].hCLL = hCLL;
    b->list[b->count].pCllTag = pCllTag;
    b->list[b->count].pAPITag = pAPITag;
    b->count++;
}

static void cb_batch_fire(const CB_BATCH *b)
{
    int i;
    if (!b) return;
    for (i = 0; i < b->count; i++) {
        b->list[i].cb(
            b->list[i].evtType,
            b->list[i].hMod,
            b->list[i].hCLL,
            b->list[i].pCllTag,
            b->list[i].pAPITag);
    }
}

/* 9.4.22 NOTE 2 fallback: CLL -> Module -> System */
static CALLBACKFNC ResolveCllCallback(PDU_CONN_STATE *c)
{
    if (c && c->EventCallback) return c->EventCallback;
    if (g.ModuleCallback) return g.ModuleCallback;
    return g.SystemCallback;
}

static CALLBACKFNC ResolveModuleCallback(void)
{
    if (g.ModuleCallback) return g.ModuleCallback;
    return g.SystemCallback;
}

static void QueueCllEvent(PDU_CONN_STATE *c, PDU_EVENT_ITEM *ev, CB_BATCH *cbs)
{
    int wasEmpty = 0;
    int dataLost = 0;
    CALLBACKFNC cb;

    if (!c || !ev) {
        if (ev) DestroyItemInternal((PDU_ITEM *)ev);
        return;
    }

    if (!evq_push_ex(&c->EvtQ, ev, &wasEmpty, &dataLost)) {
        DestroyItemInternal((PDU_ITEM *)ev);
    }

    cb = ResolveCllCallback(c);
    if (cb && cbs) {
        if (dataLost) {
            cb_batch_add(cbs, cb, PDU_EVT_DATA_LOST, c->hMod, c->hCLL, c->pCllTag, g.pAPITag);
        }
        if (wasEmpty) {
            cb_batch_add(cbs, cb, PDU_EVT_DATA_AVAILABLE, c->hMod, c->hCLL, c->pCllTag, g.pAPITag);
        }
    }
}

static void QueueModuleEvent(PDU_EVENT_ITEM *ev, CB_BATCH *cbs)
{
    int wasEmpty = 0;
    int dataLost = 0;
    CALLBACKFNC cb;

    if (!ev) return;
    if (!evq_push_ex(&g.ModuleEvtQ, ev, &wasEmpty, &dataLost)) {
        DestroyItemInternal((PDU_ITEM *)ev);
    }
    cb = ResolveModuleCallback();
    if (cb && cbs && wasEmpty) {
        cb_batch_add(cbs, cb, PDU_EVT_DATA_AVAILABLE, g.ModuleHandle, PDU_HANDLE_UNDEF, NULL, g.pAPITag);
    }
}

static void PushCllStatusEvent(PDU_CONN_STATE *c, UNUM32 hCoP, void *pCoPTag, T_PDU_STATUS st, CB_BATCH *cbs)
{
    PDU_EVENT_ITEM *ev;
    T_PDU_STATUS *pSt;

    ev = (PDU_EVENT_ITEM *)calloc(1, sizeof(PDU_EVENT_ITEM));
    pSt = (T_PDU_STATUS *)calloc(1, sizeof(T_PDU_STATUS));
    if (!ev || !pSt) {
        if (ev) free(ev);
        if (pSt) free(pSt);
        return;
    }
    *pSt = st;
    ev->ItemType = PDU_IT_STATUS;
    ev->hCop = hCoP;
    ev->pCoPTag = (hCoP == PDU_HANDLE_UNDEF) ? NULL : pCoPTag;
    ev->Timestamp = GetTimestampUs();
    ev->pData = pSt;

    logmsg("Event: CLL=%u hCoP=0x%08X STATUS=0x%04X", c->hCLL, hCoP, st);
    QueueCllEvent(c, ev, cbs);
}

static void PushCllErrorEvent(PDU_CONN_STATE *c, UNUM32 hCoP, void *pCoPTag,
                              T_PDU_ERR_EVT errCode, UNUM32 extraErr, CB_BATCH *cbs)
{
    PDU_EVENT_ITEM *ev;
    PDU_ERROR_DATA *pErr;
    UNUM32 ts = GetTimestampUs();

    c->LastErrorCode = errCode;
    c->LastErrorCoP = hCoP;
    c->LastErrorTimestamp = ts;
    c->LastErrorExtra = extraErr;

    ev = (PDU_EVENT_ITEM *)calloc(1, sizeof(PDU_EVENT_ITEM));
    pErr = (PDU_ERROR_DATA *)calloc(1, sizeof(PDU_ERROR_DATA));
    if (!ev || !pErr) {
        if (ev) free(ev);
        if (pErr) free(pErr);
        return;
    }
    pErr->ErrorCodeId = errCode;
    pErr->ExtraErrorInfoId = extraErr;
    ev->ItemType = PDU_IT_ERROR;
    ev->hCop = hCoP;
    ev->pCoPTag = (hCoP == PDU_HANDLE_UNDEF) ? NULL : pCoPTag;
    ev->Timestamp = ts;
    ev->pData = pErr;

    logmsg("Event: CLL=%u hCoP=0x%08X ERROR=0x%04X extra=0x%08X", c->hCLL, hCoP, errCode, extraErr);
    QueueCllEvent(c, ev, cbs);
}

static void PushCllInfoEvent(PDU_CONN_STATE *c, T_PDU_INFO infoCode, UNUM32 extraInfo, CB_BATCH *cbs)
{
    PDU_EVENT_ITEM *ev;
    PDU_INFO_DATA *pInf;

    ev = (PDU_EVENT_ITEM *)calloc(1, sizeof(PDU_EVENT_ITEM));
    pInf = (PDU_INFO_DATA *)calloc(1, sizeof(PDU_INFO_DATA));
    if (!ev || !pInf) {
        if (ev) free(ev);
        if (pInf) free(pInf);
        return;
    }
    pInf->InfoCode = infoCode;
    pInf->ExtraInfoData = extraInfo;
    ev->ItemType = PDU_IT_INFO;
    ev->hCop = PDU_HANDLE_UNDEF;
    ev->pCoPTag = NULL;
    ev->Timestamp = GetTimestampUs();
    ev->pData = pInf;

    QueueCllEvent(c, ev, cbs);
}

/* =========================================================================
 * ComParam & URID Deep-Copy / Buffer Management Helpers
 * ========================================================================= */
static void FreeParamData(PDU_PARAM_ITEM *p)
{
    if (!p || !p->pComParamData) return;

    switch (p->ComParamDataType) {
    case PDU_PT_BYTEFIELD: {
        PDU_PARAM_BYTEFIELD_DATA *bf = (PDU_PARAM_BYTEFIELD_DATA *)p->pComParamData;
        if (bf->pDataArray) free(bf->pDataArray);
        free(bf);
        break;
    }
    case PDU_PT_LONGFIELD: {
        PDU_PARAM_LONGFIELD_DATA *lf = (PDU_PARAM_LONGFIELD_DATA *)p->pComParamData;
        if (lf->pDataArray) free(lf->pDataArray);
        free(lf);
        break;
    }
    case PDU_PT_STRUCTFIELD: {
        PDU_PARAM_STRUCTFIELD_DATA *sf = (PDU_PARAM_STRUCTFIELD_DATA *)p->pComParamData;
        if (sf->pStructArray) free(sf->pStructArray);
        free(sf);
        break;
    }
    default:
        free(p->pComParamData);
        break;
    }
    p->pComParamData = NULL;
}

static int DeepCopyParam(PDU_PARAM_ITEM *dst, const PDU_PARAM_ITEM *src)
{
    if (!dst || !src) return 0;

    dst->ItemType = PDU_IT_PARAM;
    dst->ComParamId = src->ComParamId;
    dst->ComParamDataType = src->ComParamDataType;
    dst->ComParamClass = src->ComParamClass;
    dst->pComParamData = NULL;

    if (!src->pComParamData) return 1;

    switch (src->ComParamDataType) {
    case PDU_PT_UNUM8:
    case PDU_PT_SNUM8:
        dst->pComParamData = calloc(1, 1);
        if (!dst->pComParamData) return 0;
        *(UNUM8 *)dst->pComParamData = *(const UNUM8 *)src->pComParamData;
        break;

    case PDU_PT_UNUM16:
    case PDU_PT_SNUM16:
        dst->pComParamData = calloc(1, 2);
        if (!dst->pComParamData) return 0;
        *(UNUM16 *)dst->pComParamData = *(const UNUM16 *)src->pComParamData;
        break;

    case PDU_PT_UNUM32:
    case PDU_PT_SNUM32:
        dst->pComParamData = calloc(1, 4);
        if (!dst->pComParamData) return 0;
        *(UNUM32 *)dst->pComParamData = *(const UNUM32 *)src->pComParamData;
        break;

    case PDU_PT_BYTEFIELD: {
        const PDU_PARAM_BYTEFIELD_DATA *s = (const PDU_PARAM_BYTEFIELD_DATA *)src->pComParamData;
        PDU_PARAM_BYTEFIELD_DATA *d = (PDU_PARAM_BYTEFIELD_DATA *)calloc(1, sizeof(PDU_PARAM_BYTEFIELD_DATA));
        UNUM32 allocLen;
        UNUM32 copyLen;
        if (!d) return 0;
        allocLen = (s->ParamMaxLen >= s->ParamActLen) ? s->ParamMaxLen : s->ParamActLen;
        copyLen = s->ParamActLen;
        d->ParamMaxLen = allocLen;
        d->ParamActLen = copyLen;
        if (allocLen > 0) {
            d->pDataArray = (UNUM8 *)calloc(1, allocLen);
            if (!d->pDataArray) { free(d); return 0; }
            if (s->pDataArray && copyLen > 0) {
                memcpy(d->pDataArray, s->pDataArray, copyLen);
            }
        }
        dst->pComParamData = d;
        break;
    }

    case PDU_PT_LONGFIELD: {
        const PDU_PARAM_LONGFIELD_DATA *s = (const PDU_PARAM_LONGFIELD_DATA *)src->pComParamData;
        PDU_PARAM_LONGFIELD_DATA *d = (PDU_PARAM_LONGFIELD_DATA *)calloc(1, sizeof(PDU_PARAM_LONGFIELD_DATA));
        UNUM32 allocLen;
        UNUM32 copyLen;
        if (!d) return 0;
        allocLen = (s->ParamMaxLen >= s->ParamActLen) ? s->ParamMaxLen : s->ParamActLen;
        copyLen = s->ParamActLen;
        d->ParamMaxLen = allocLen;
        d->ParamActLen = copyLen;
        if (allocLen > 0) {
            d->pDataArray = (UNUM32 *)calloc(allocLen, sizeof(UNUM32));
            if (!d->pDataArray) { free(d); return 0; }
            if (s->pDataArray && copyLen > 0) {
                memcpy(d->pDataArray, s->pDataArray, copyLen * sizeof(UNUM32));
            }
        }
        dst->pComParamData = d;
        break;
    }

    case PDU_PT_STRUCTFIELD: {
        const PDU_PARAM_STRUCTFIELD_DATA *s = (const PDU_PARAM_STRUCTFIELD_DATA *)src->pComParamData;
        PDU_PARAM_STRUCTFIELD_DATA *d = (PDU_PARAM_STRUCTFIELD_DATA *)calloc(1, sizeof(PDU_PARAM_STRUCTFIELD_DATA));
        UNUM32 elemSize = 6; /* Both SESS_TIMING and ACCESS_TIMING are 6 bytes */
        UNUM32 allocCount;
        UNUM32 copyCount;
        if (!d) return 0;
        allocCount = (s->ParamMaxEntries >= s->ParamActEntries) ? s->ParamMaxEntries : s->ParamActEntries;
        copyCount = s->ParamActEntries;
        d->ComParamStructType = s->ComParamStructType;
        d->ParamMaxEntries = allocCount;
        d->ParamActEntries = copyCount;
        if (allocCount > 0) {
            d->pStructArray = calloc(allocCount, elemSize);
            if (!d->pStructArray) { free(d); return 0; }
            if (s->pStructArray && copyCount > 0) {
                memcpy(d->pStructArray, s->pStructArray, copyCount * elemSize);
            }
        }
        dst->pComParamData = d;
        break;
    }

    default:
        return 0;
    }
    return 1;
}

static UNUM32 ReadParamU32(const PDU_PARAM_ITEM *p, UNUM32 fallback)
{
    if (!p || !p->pComParamData) return fallback;
    switch (p->ComParamDataType) {
    case PDU_PT_UNUM8:
    case PDU_PT_SNUM8:
        return (UNUM32)(*(const UNUM8 *)p->pComParamData);
    case PDU_PT_UNUM16:
    case PDU_PT_SNUM16:
        return (UNUM32)(*(const UNUM16 *)p->pComParamData);
    case PDU_PT_UNUM32:
    case PDU_PT_SNUM32:
        return *(const UNUM32 *)p->pComParamData;
    default:
        return fallback;
    }
}

static void CpBuffer_Free(CP_BUFFER *buf)
{
    size_t i;
    if (!buf) return;
    for (i = 0; i < NUM_COMPARAM_DEFS; i++) {
        FreeParamData(&buf->Items[i]);
    }
    memset(buf, 0, sizeof(CP_BUFFER));
}

static void CpBuffer_InitDefaults(CP_BUFFER *buf, UNUM32 protocolId)
{
    size_t i;
    CpBuffer_Free(buf);

    for (i = 0; i < NUM_COMPARAM_DEFS; i++) {
        const MDF_COMPARAM_DEF *def = &g_ComParamDefs[i];
        PDU_PARAM_ITEM *it = &buf->Items[i];
        UNUM32 defVal = def->DefaultU32;

        /* Protocol-specific overrides from MDI2.mdi */
        if (protocolId == PROTO_ID_ISO15031_J1850VPW) {
            if (def->ComParamId == CP_RC23RequestTime) defVal = 1000000UL;
            if (def->ComParamId == CP_TesterPresentAddrMode) defVal = 1UL;
            if (def->ComParamId == CP_TesterPresentTime) defVal = 1000000UL;
        }
        /* Shared physical BusType parameters inherit active physical values (B.3.2 Table B.6) */
        if (def->ComParamId == CP_Baudrate) defVal = g.PhysBaudrate;
        if (def->ComParamId == CP_J1850IFRCtrl) defVal = g.PhysIFRCtrl;
        if (def->ComParamId == CP_Loopback) defVal = g.PhysLoopback;
        if (def->ComParamId == CP_TransmitIndEnable) defVal = g.PhysTransmitInd;
        if (def->ComParamId == CP_StartMsgIndEnable) defVal = g.PhysStartMsgInd;
        if (def->ComParamId == CP_TerminationType) defVal = g.PhysTermination;

        it->ItemType = PDU_IT_PARAM;
        it->ComParamId = def->ComParamId;
        it->ComParamDataType = def->DataType;
        it->ComParamClass = def->ParamClass;

        if (def->DataType == PDU_PT_UNUM32) {
            UNUM32 *pv = (UNUM32 *)calloc(1, sizeof(UNUM32));
            if (pv) *pv = defVal;
            it->pComParamData = pv;
        } else if (def->DataType == PDU_PT_BYTEFIELD) {
            PDU_PARAM_BYTEFIELD_DATA *bf = (PDU_PARAM_BYTEFIELD_DATA *)calloc(1, sizeof(PDU_PARAM_BYTEFIELD_DATA));
            if (bf) {
                bf->ParamMaxLen = def->ByteMaxLen;
                bf->ParamActLen = def->ByteActLen;
                if (def->ByteMaxLen > 0) {
                    bf->pDataArray = (UNUM8 *)calloc(1, def->ByteMaxLen);
                    if (bf->pDataArray && def->ByteActLen > 0) {
                        bf->pDataArray[0] = def->DefaultByte0;
                    }
                }
            }
            it->pComParamData = bf;
        }
    }
}

static void CpBuffer_Copy(CP_BUFFER *dst, const CP_BUFFER *src, int skipPhysicalAndTP)
{
    size_t i;
    for (i = 0; i < NUM_COMPARAM_DEFS; i++) {
        T_PDU_PC cls = g_ComParamDefs[i].ParamClass;
        if (skipPhysicalAndTP && (cls == PDU_PC_BUSTYPE || cls == PDU_PC_TESTER_PRESENT)) {
            continue;
        }
        FreeParamData(&dst->Items[i]);
        DeepCopyParam(&dst->Items[i], &src->Items[i]);
    }
}

static PDU_PARAM_ITEM *CpBuffer_Find(CP_BUFFER *buf, UNUM32 paramId)
{
    size_t i;
    for (i = 0; i < NUM_COMPARAM_DEFS; i++) {
        if (buf->Items[i].ComParamId == paramId) {
            return &buf->Items[i];
        }
    }
    return NULL;
}

static UNUM32 CpBuffer_GetU32(const CP_BUFFER *buf, UNUM32 paramId, UNUM32 fallback)
{
    size_t i;
    for (i = 0; i < NUM_COMPARAM_DEFS; i++) {
        if (buf->Items[i].ComParamId == paramId) {
            return ReadParamU32(&buf->Items[i], fallback);
        }
    }
    return fallback;
}

static void BuildCpSnapshot(CP_SNAPSHOT *snap, const CP_BUFFER *buf, const CP_BUFFER *activeBuf, int useTemp)
{
    const CP_BUFFER *physSrc = activeBuf;
    const CP_BUFFER *src = useTemp ? buf : activeBuf;

    snap->P2MaxUs = CpBuffer_GetU32(src, CP_P2Max, 100000UL);
    snap->P3MinUs = CpBuffer_GetU32(src, CP_P3Min, 55000UL);
    snap->CyclicRespTimeoutUs = CpBuffer_GetU32(src, CP_CyclicRespTimeout, 0UL);
    snap->HeaderFormatJ1850 = CpBuffer_GetU32(src, CP_HeaderFormatJ1850, 3UL);
    snap->RequestAddrMode = CpBuffer_GetU32(src, CP_RequestAddrMode, 2UL);
    snap->TesterSrcAddr = (UNUM8)(CpBuffer_GetU32(src, CP_TesterSourceAddress, 0xF1UL) & 0xFF);
    snap->PhysReqHdr = (UNUM8)(CpBuffer_GetU32(src, CP_PhysReqFormatPriorityType, 0x6CUL) & 0xFF);
    snap->PhysReqTgt = (UNUM8)(CpBuffer_GetU32(src, CP_PhysReqTargetAddr, 0x10UL) & 0xFF);
    snap->FuncReqHdr = (UNUM8)(CpBuffer_GetU32(src, CP_FuncReqFormatPriorityType, 0x68UL) & 0xFF);
    snap->FuncReqTgt = (UNUM8)(CpBuffer_GetU32(src, CP_FuncReqTargetAddr, 0x6AUL) & 0xFF);

    /* Physical ComParams cannot be changed via TempParamUpdate (9.4.15.10 NOTE) */
    snap->Loopback = CpBuffer_GetU32(physSrc, CP_Loopback, g.PhysLoopback);
    snap->TransmitIndEnable = CpBuffer_GetU32(physSrc, CP_TransmitIndEnable, g.PhysTransmitInd);
}

/* Promote Working -> Active ComParams, checking physical lock (9.4.11.2(b) & 9.4.13.3(b)) */
static void PromoteWorkingComParams(PDU_CONN_STATE *c, CB_BATCH *cbs)
{
    int lockedMismatch = 0;
    size_t i;

    for (i = 0; i < NUM_COMPARAM_DEFS; i++) {
        T_PDU_PC cls = g_ComParamDefs[i].ParamClass;
        UNUM32 pid = g_ComParamDefs[i].ComParamId;

        if (cls == PDU_PC_BUSTYPE && c->BusTypeId == BUSTYPE_J1850_VPW) {
            UNUM32 wVal = ReadParamU32(&c->WorkingCP.Items[i], 0);
            UNUM32 curPhys = wVal;
            if (pid == CP_Baudrate) curPhys = g.PhysBaudrate;
            else if (pid == CP_J1850IFRCtrl) curPhys = g.PhysIFRCtrl;
            else if (pid == CP_Loopback) curPhys = g.PhysLoopback;
            else if (pid == CP_TransmitIndEnable) curPhys = g.PhysTransmitInd;
            else if (pid == CP_StartMsgIndEnable) curPhys = g.PhysStartMsgInd;
            else if (pid == CP_TerminationType) curPhys = g.PhysTermination;

            if (g.LockedParamCLL != 0 && g.LockedParamCLL != c->hCLL) {
                if (wVal != curPhys) {
                    lockedMismatch = 1;
                }
                continue; /* Locked physical ComParams are not changed */
            }

            if (pid == CP_Baudrate) g.PhysBaudrate = wVal;
            else if (pid == CP_J1850IFRCtrl) g.PhysIFRCtrl = wVal;
            else if (pid == CP_Loopback) g.PhysLoopback = wVal;
            else if (pid == CP_TransmitIndEnable) g.PhysTransmitInd = wVal;
            else if (pid == CP_StartMsgIndEnable) g.PhysStartMsgInd = wVal;
            else if (pid == CP_TerminationType) g.PhysTermination = wVal;
        }

        FreeParamData(&c->ActiveCP.Items[i]);
        DeepCopyParam(&c->ActiveCP.Items[i], &c->WorkingCP.Items[i]);
    }

    if (lockedMismatch) {
        PushCllErrorEvent(c, PDU_HANDLE_UNDEF, NULL, PDU_ERR_EVT_RSC_LOCKED, 0, cbs);
    }
}

/* =========================================================================
 * URID Table Allocation, Deep-Copy & Sync Helpers (9.4.27 - 9.4.28, Table 67)
 * ========================================================================= */
static void FreeURIDTableItem(PDU_UNIQUE_RESP_ID_TABLE_ITEM *tbl)
{
    UNUM32 i, p;
    if (!tbl) return;

    if (tbl->pUniqueData) {
        for (i = 0; i < tbl->NumEntries; i++) {
            PDU_ECU_UNIQUE_RESP_DATA *e = &tbl->pUniqueData[i];
            if (e->pParams) {
                for (p = 0; p < e->NumParamItems; p++) {
                    FreeParamData(&e->pParams[p]);
                }
                free(e->pParams);
                e->pParams = NULL;
            }
        }
        free(tbl->pUniqueData);
        tbl->pUniqueData = NULL;
    }
    free(tbl);
}

static PDU_UNIQUE_RESP_ID_TABLE_ITEM *CreateDefaultURIDTemplate(void)
{
    /* Table J.1: Default J1850 VPW URID template (id = PDU_ID_UNDEF, EcuRespSourceAddress initial = 0xFF) */
    static const struct { UNUM32 id; UNUM32 val; } kDefaults[4] = {
        { CP_FuncRespFormatPriorityType, 0x48UL },
        { CP_FuncRespTargetAddr,         0x6BUL },
        { CP_PhysRespFormatPriorityType, 0x6CUL },
        { CP_EcuRespSourceAddress,       0xFFUL }
    };
    PDU_UNIQUE_RESP_ID_TABLE_ITEM *tbl;
    PDU_ECU_UNIQUE_RESP_DATA *entry;
    PDU_PARAM_ITEM *params;
    int i;

    tbl = (PDU_UNIQUE_RESP_ID_TABLE_ITEM *)calloc(1, sizeof(PDU_UNIQUE_RESP_ID_TABLE_ITEM));
    if (!tbl) return NULL;

    entry = (PDU_ECU_UNIQUE_RESP_DATA *)calloc(1, sizeof(PDU_ECU_UNIQUE_RESP_DATA));
    if (!entry) { free(tbl); return NULL; }

    params = (PDU_PARAM_ITEM *)calloc(4, sizeof(PDU_PARAM_ITEM));
    if (!params) { free(entry); free(tbl); return NULL; }

    tbl->ItemType = PDU_IT_UNIQUE_RESP_ID_TABLE;
    tbl->NumEntries = 1;
    tbl->pUniqueData = entry;

    entry->UniqueRespIdentifier = PDU_ID_UNDEF;
    entry->NumParamItems = 4;
    entry->pParams = params;

    for (i = 0; i < 4; i++) {
        UNUM32 *pv = (UNUM32 *)calloc(1, sizeof(UNUM32));
        if (!pv) {
            FreeURIDTableItem(tbl);
            return NULL;
        }
        *pv = kDefaults[i].val;
        params[i].ItemType = PDU_IT_PARAM;
        params[i].ComParamId = kDefaults[i].id;
        params[i].ComParamDataType = PDU_PT_UNUM32;
        params[i].ComParamClass = PDU_PC_UNIQUE_ID;
        params[i].pComParamData = pv;
    }
    return tbl;
}

static PDU_UNIQUE_RESP_ID_TABLE_ITEM *CloneURIDTableItem(const PDU_UNIQUE_RESP_ID_TABLE_ITEM *src)
{
    PDU_UNIQUE_RESP_ID_TABLE_ITEM *dst;
    UNUM32 i, p;

    if (!src) return NULL;
    dst = (PDU_UNIQUE_RESP_ID_TABLE_ITEM *)calloc(1, sizeof(PDU_UNIQUE_RESP_ID_TABLE_ITEM));
    if (!dst) return NULL;

    dst->ItemType = PDU_IT_UNIQUE_RESP_ID_TABLE;
    dst->NumEntries = src->NumEntries;

    if (src->NumEntries > 0 && src->pUniqueData) {
        dst->pUniqueData = (PDU_ECU_UNIQUE_RESP_DATA *)calloc(src->NumEntries, sizeof(PDU_ECU_UNIQUE_RESP_DATA));
        if (!dst->pUniqueData) {
            free(dst);
            return NULL;
        }
        for (i = 0; i < src->NumEntries; i++) {
            const PDU_ECU_UNIQUE_RESP_DATA *se = &src->pUniqueData[i];
            PDU_ECU_UNIQUE_RESP_DATA *de = &dst->pUniqueData[i];
            de->UniqueRespIdentifier = se->UniqueRespIdentifier;
            de->NumParamItems = se->NumParamItems;
            if (se->NumParamItems > 0 && se->pParams) {
                de->pParams = (PDU_PARAM_ITEM *)calloc(se->NumParamItems, sizeof(PDU_PARAM_ITEM));
                if (!de->pParams) {
                    FreeURIDTableItem(dst);
                    return NULL;
                }
                for (p = 0; p < se->NumParamItems; p++) {
                    if (!DeepCopyParam(&de->pParams[p], &se->pParams[p])) {
                        FreeURIDTableItem(dst);
                        return NULL;
                    }
                    de->pParams[p].ComParamClass = PDU_PC_UNIQUE_ID;
                }
            }
        }
    }
    return dst;
}

static void FreeVPWURIDTable(VPW_URID_TABLE *t)
{
    if (!t) return;
    if (t->pEntries) {
        free(t->pEntries);
        t->pEntries = NULL;
    }
    t->NumEntries = 0;
}

static void Cll_SyncURID(PDU_CONN_STATE *c)
{
    PDU_UNIQUE_RESP_ID_TABLE_ITEM *tbl;
    UNUM32 i, p;

    if (!c) return;
    FreeVPWURIDTable(&c->ActiveURID);

    if (!c->URIDSetByApp) {
        /* Prior to PDUSetUniqueRespIdTable: default catch-all entry (PDU_ID_UNDEF, Table J.1 & J.1.3.2.2) */
        c->ActiveURID.pEntries = (VPW_URID_ENTRY *)calloc(1, sizeof(VPW_URID_ENTRY));
        if (c->ActiveURID.pEntries) {
            c->ActiveURID.NumEntries = 1;
            c->ActiveURID.pEntries[0].UniqueRespIdentifier = PDU_ID_UNDEF;
            c->ActiveURID.pEntries[0].IsCatchAll = 1;
            c->ActiveURID.pEntries[0].FuncRespHdr = (UNUM8)(CpBuffer_GetU32(&c->ActiveCP, CP_FuncRespFormatPriorityType, 0x48UL) & 0xFF);
            c->ActiveURID.pEntries[0].FuncRespTgt = (UNUM8)(CpBuffer_GetU32(&c->ActiveCP, CP_FuncRespTargetAddr, 0x6BUL) & 0xFF);
            c->ActiveURID.pEntries[0].PhysRespHdr = (UNUM8)(CpBuffer_GetU32(&c->ActiveCP, CP_PhysRespFormatPriorityType, 0x6CUL) & 0xFF);
            c->ActiveURID.pEntries[0].EcuSrcAddr = 0xFF;
        }
        return;
    }

    tbl = c->pWorkingURID;
    if (!tbl || tbl->NumEntries == 0 || !tbl->pUniqueData) return;

    c->ActiveURID.pEntries = (VPW_URID_ENTRY *)calloc(tbl->NumEntries, sizeof(VPW_URID_ENTRY));
    if (!c->ActiveURID.pEntries) return;
    c->ActiveURID.NumEntries = tbl->NumEntries;

    for (i = 0; i < tbl->NumEntries; i++) {
        PDU_ECU_UNIQUE_RESP_DATA *src = &tbl->pUniqueData[i];
        VPW_URID_ENTRY *dst = &c->ActiveURID.pEntries[i];

        dst->UniqueRespIdentifier = src->UniqueRespIdentifier;
        dst->FuncRespHdr = 0x48;
        dst->FuncRespTgt = 0x6B;
        dst->PhysRespHdr = 0x6C;
        dst->EcuSrcAddr = 0xFF;
        dst->IsCatchAll = (src->UniqueRespIdentifier == PDU_ID_UNDEF && src->NumParamItems == 0);

        for (p = 0; p < src->NumParamItems; p++) {
            PDU_PARAM_ITEM *cp = &src->pParams[p];
            UNUM32 val;
            if (!cp || !cp->pComParamData) continue;
            val = ReadParamU32(cp, 0);

            switch (cp->ComParamId) {
            case CP_FuncRespFormatPriorityType:
                dst->FuncRespHdr = (UNUM8)(val & 0xFF);
                dst->HasFuncHdr = 1;
                break;
            case CP_FuncRespTargetAddr:
                dst->FuncRespTgt = (UNUM8)(val & 0xFF);
                dst->HasFuncTgt = 1;
                break;
            case CP_PhysRespFormatPriorityType:
                dst->PhysRespHdr = (UNUM8)(val & 0xFF);
                dst->HasPhysHdr = 1;
                break;
            case CP_EcuRespSourceAddress:
                dst->EcuSrcAddr = (UNUM8)(val & 0xFF);
                dst->HasSrcAddr = 1;
                break;
            default:
                break;
            }
        }
        if (src->UniqueRespIdentifier == PDU_ID_UNDEF && (!dst->HasSrcAddr || dst->EcuSrcAddr == 0xFF)) {
            dst->IsCatchAll = 1;
        }
        logmsg("Cll_SyncURID: [%u] URID=0x%08X func=0x%02X/0x%02X phys=0x%02X src=0x%02X catchAll=%d",
            i, dst->UniqueRespIdentifier, dst->FuncRespHdr, dst->FuncRespTgt,
            dst->PhysRespHdr, dst->EcuSrcAddr, dst->IsCatchAll);
    }
}

/* Match 3-byte J1850 header against ActiveURID per 9.4.28.7, Table 67 & Annex J.1.3.2.2 */
static int MatchURID(PDU_CONN_STATE *c, const UNUM8 *raw, UNUM32 rawLen,
                     UNUM8 testerAddr, UNUM32 *pMatchedUrid)
{
    UNUM32 i;
    const VPW_URID_ENTRY *catchAllEntry = NULL;

    if (pMatchedUrid) *pMatchedUrid = PDU_ID_UNDEF;
    if (!c) return 0;

    /* 9.2.6.3.6 RawMode: client handles headers & ECU binding */
    if (c->RawMode) {
        if (pMatchedUrid) *pMatchedUrid = PDU_ID_UNDEF;
        return 1;
    }

    if (rawLen < 3) return 0;

    /* 9.4.28.7.2: First check all known ECU entries */
    for (i = 0; i < c->ActiveURID.NumEntries; i++) {
        VPW_URID_ENTRY *e = &c->ActiveURID.pEntries[i];
        int funcMatch = 0;
        int physMatch = 0;

        if (e->IsCatchAll) {
            catchAllEntry = e;
            continue;
        }
        if (e->HasSrcAddr && raw[2] != e->EcuSrcAddr) {
            continue;
        }

        /* Functional response check (Table 67: FuncRespTargetAddr OR TesterSourceAddr) */
        if (raw[0] == e->FuncRespHdr &&
            (raw[1] == e->FuncRespTgt || raw[1] == testerAddr)) {
            funcMatch = 1;
        }
        /* Physical response check (Table 67 + GM Class 2 0x6C / 0x2C / 0x48 replies to TesterSourceAddr) */
        if ((raw[0] == e->PhysRespHdr || raw[0] == 0x6C || raw[0] == 0x2C) &&
            raw[1] == testerAddr) {
            physMatch = 1;
        }

        if (funcMatch || physMatch) {
            if (pMatchedUrid) *pMatchedUrid = e->UniqueRespIdentifier;
            return 1;
        }
    }

    /* 9.4.28.7.3 & J.1.3.2.2: Unknown ECU handling via PDU_ID_UNDEF catch-all entry (rejects 0x08 FF chatter) */
    if (catchAllEntry) {
        UNUM8 fHdr = catchAllEntry->HasFuncHdr
            ? catchAllEntry->FuncRespHdr
            : (UNUM8)(CpBuffer_GetU32(&c->ActiveCP, CP_FuncRespFormatPriorityType, 0x48UL) & 0xFF);
        UNUM8 fTgt = catchAllEntry->HasFuncTgt
            ? catchAllEntry->FuncRespTgt
            : (UNUM8)(CpBuffer_GetU32(&c->ActiveCP, CP_FuncRespTargetAddr, 0x6BUL) & 0xFF);
        UNUM8 pHdr = catchAllEntry->HasPhysHdr
            ? catchAllEntry->PhysRespHdr
            : (UNUM8)(CpBuffer_GetU32(&c->ActiveCP, CP_PhysRespFormatPriorityType, 0x6CUL) & 0xFF);

        if ((raw[0] == fHdr && (raw[1] == fTgt || raw[1] == testerAddr)) ||
            ((raw[0] == pHdr || raw[0] == 0x6C || raw[0] == 0x2C) && raw[1] == testerAddr)) {
            if (pMatchedUrid) *pMatchedUrid = PDU_ID_UNDEF;
            return 1;
        }
    }
    return 0;
}

/* =========================================================================
 * Software & Hardware Message Filtering (9.5.13 Figure 27)
 * ========================================================================= */
static void EnsureHardwarePassAllFilter(void)
{
    PASSTHRU_MSG mask;
    PASSTHRU_MSG pat;
    unsigned long fid = 0;
    long ret;
    long clrRet = 0;

    if (!g.VpwChannelOpen || g.VpwChannelID == (unsigned long)-1) return;
    if (g.VpwPassAllFilterID != (unsigned long)-1) return;

    if (g.pfIoctl) {
        clrRet = g.pfIoctl(g.VpwChannelID, IOCTL_CLEAR_MSG_FILTERS, NULL, NULL);
        if (clrRet != J2534_STATUS_NOERROR) {
            /* Legacy SM2 clear-filter fallback ID 9 */
            clrRet = g.pfIoctl(g.VpwChannelID, 9UL, NULL, NULL);
        }
    }

    memset(&mask, 0, sizeof(mask));
    memset(&pat, 0, sizeof(pat));
    mask.ProtocolID = J2534_J1850VPW;
    pat.ProtocolID = J2534_J1850VPW;
    mask.DataSize = 1;
    pat.DataSize = 1;
    mask.Data[0] = 0x00;
    pat.Data[0] = 0x00;

    ret = g.pfStartFilter(g.VpwChannelID, J2534_PASS_FILTER, &mask, &pat, NULL, &fid);
    logmsg("EnsureHardwarePassAllFilter: clr=%ld startRet=%ld fid=%lu", clrRet, ret, fid);
    if (ret == J2534_STATUS_NOERROR) {
        g.VpwPassAllFilterID = fid;
    }
}

/*
 * 9.5.13.1 Figure 27 MSG_FILTER block diagram:
 * - If client overrode filters via START/STOP/CLEAR_MSG_FILTER:
 *   * If 0 filters remain (e.g. after CLEAR_MSG_FILTER), block or pass?
 *     Note: In Tech2Win (mdi2_shim.log lines 313-317), CLEAR_MSG_FILTER is immediately
 *     followed by START_MSG_FILTER; if no pass filters are configured, pass unless blocked;
 *     if >= 1 pass filters exist, frame MUST match at least one PASS filter AND zero BLOCK filters!
 * - If client did NOT override filters, auto-filtering is handled by MatchURID.
 */
static int Cll_PassSoftwareFilters(PDU_CONN_STATE *c, const PASSTHRU_MSG *msg)
{
    UNUM32 i, j;
    int hasPassFilter = 0;
    int passMatched = 0;

    if (!c || !msg) return 0;
    if (!c->FilterOverrideByIoCtl) return 1;
    if (!c->pActiveFilters || !c->pActiveFilters->pFilterData || c->pActiveFilters->NumFilterEntries == 0) {
        return 1;
    }

    for (i = 0; i < c->pActiveFilters->NumFilterEntries; i++) {
        const PDU_IO_FILTER_DATA *f = &c->pActiveFilters->pFilterData[i];
        UNUM32 cmpSz = f->FilterCompareSize;
        int match = 1;
        int isPass = (f->FilterType == PDU_FLT_PASS || f->FilterType == PDU_FLT_PASS_UUDT);
        int isBlock = (f->FilterType == PDU_FLT_BLOCK || f->FilterType == PDU_FLT_BLOCK_UUDT);

        if (!isPass && !isBlock) continue;
        if (isPass) hasPassFilter = 1;

        if (cmpSz > 12) cmpSz = 12;
        if (msg->DataSize < cmpSz) {
            match = 0;
        } else {
            for (j = 0; j < cmpSz; j++) {
                if ((msg->Data[j] & f->FilterMaskMessage[j]) !=
                    (f->FilterPatternMessage[j] & f->FilterMaskMessage[j])) {
                    match = 0;
                    break;
                }
            }
        }

        if (match) {
            if (isBlock) {
                /* 9.5.13: Messages matching a pass filter are still blocked by a block filter */
                return 0;
            }
            if (isPass) {
                passMatched = 1;
            }
        }
    }

    return hasPassFilter ? passMatched : 1;
}

static int Cll_HasSpecificPassFilter(const PDU_CONN_STATE *c)
{
    UNUM32 i, j;
    if (!c || !c->FilterOverrideByIoCtl || !c->pActiveFilters || !c->pActiveFilters->pFilterData) {
        return 0;
    }
    for (i = 0; i < c->pActiveFilters->NumFilterEntries; i++) {
        const PDU_IO_FILTER_DATA *f = &c->pActiveFilters->pFilterData[i];
        UNUM32 cmpSz = (f->FilterCompareSize > 12) ? 12 : f->FilterCompareSize;
        if (f->FilterType != PDU_FLT_PASS && f->FilterType != PDU_FLT_PASS_UUDT) {
            continue;
        }
        for (j = 0; j < cmpSz; j++) {
            if (f->FilterMaskMessage[j] != 0) {
                return 1;
            }
        }
    }
    return 0;
}

/*
 * SAE J1850 VPW Node-Address & Diagnostic Frame Filter (Ghidra 0x8501 J1850NodeAddr = 0xF1 parity):
 * Real Tech 2 (MC68HC58) and GM MDI / VXDIAG filter J1850 VPW frames in hardware by NodeAddr (0xF1):
 * - Physical (Node-to-Node, bit 2 = 0x04 set, e.g. 0x6C/0x4C/0x2C/0xEC): accept frames targeting
 *   testerAddr (0xF1) or off-board diagnostic tool range (0xF0..0xFD).
 * - Functional (bit 2 = 0x04 clear): accept legislated/diagnostic functional targets (0x6B, 0x6A,
 *   0xFE, or testerAddr/0xF0..0xFD) and reject unsolicited inter-module operational chatter
 *   (08 FF SOH heartbeats, 28 FF BCM status, 8A F3 chimes, E8 FF / RPM / speed broadcasts)
 *   so Tech2Win's emulated 68332 VCI RX FIFO never overflows while idle in menus!
 */
static int IsVpwDiagnosticOrTesterFrame(const UNUM8 *raw, UNUM32 rawLen, UNUM8 testerAddr)
{
    UNUM8 hdr;
    UNUM8 dst;
    if (!raw || rawLen < 3) return 0;
    hdr = raw[0];
    dst = raw[1];
    if ((hdr & 0x04) != 0) {
        /* Physical (Node-to-Node) addressing: target is a physical node ID (0xF1 / 0xF0..0xFD tester) */
        return (dst == testerAddr || (dst >= 0xF0 && dst <= 0xFD));
    }
    /* Functional addressing: dst is SAE J2178 Primary ID (0xF3 = Chimes, 0xFF = SOH, etc. are NOT testers!) */
    return (dst == 0x6B || dst == 0x6A || dst == 0xFE || dst == testerAddr);
}

/*
 * Context-aware Class 2 RX acceptance:
 * 1. Always accept diagnostic/tester frames (6C F1 <ecu> ..., 48 6B ..., etc.) and explicit PASS filter masks.
 * 2. In RawMode passive monitor sessions (TxCount == 0, e.g. Tech2Win Class 2 SOH check), accept Class 2
 *    broadcasts (08 FF <ecu> 03, 28 FF ..., etc.) with queue backpressure cap (EvtQ.count < 32).
 * 3. In RawMode Class 2 Message Monitor Ping sessions (TX [6C FE F1 20]) or functional J2178 status queries
 *    ((LastTxHdr & 0x04) == 0 && LastTxDst != 0x6A, e.g. TX [49 FE F1 06]), keep passing 08 FF / 28 FF SOH
 *    and functional status frames so pinged modules stay Active continuously instead of timing out after 2s!
 * 4. During physical single-ECU / diagnostic 0x6C sessions (e.g. 6C 10 F1 ..., 6C FE F1 19 ...), suppress
 *    unsolicited inter-module chatter so Tech2Win's emulated 68332 VCI RX FIFO never overflows in menus.
 */
static int ShouldAcceptVpwRxFrame(const PDU_CONN_STATE *c, const PASSTHRU_MSG *msg,
                                  pdu_u64 nowUs, UNUM8 testerAddr, int isDiagHdr)
{
    UNUSED(msg);
    UNUSED(nowUs);
    UNUSED(testerAddr);
    if (isDiagHdr) return 1;
    if (!c || c->BusTypeId != BUSTYPE_J1850_VPW) return 1;
    if (Cll_HasSpecificPassFilter(c)) return 1;
    if (!c->RawMode) return 1; /* Non-Raw mode filters via URID + ExpectedResponse */
    if (c->EvtQ.count >= 32) return 0; /* Backpressure guard against unread FIFO buildup */

    if (c->TxCount == 0) {
        /* Passive Class 2 bus / SOH monitor (no diagnostic TX sent on this CLL) */
        return 1;
    }
    if ((c->LastTxHdr & 0x04) == 0 && c->LastTxDst != 0x6A) {
        /* Functional J2178 status query (e.g. [49 FE F1 06]): pass functional reports & SOH */
        return 1;
    }
    if (c->LastTxHdr == 0x6C && c->LastTxDst == 0xFE && c->LastTxSid == 0x20) {
        /* Class 2 Message Monitor broadcast ping [6C FE F1 20]: keep passing 08 FF <ecu> 03 SOH heartbeats! */
        return 1;
    }
    return 0;
}

/* =========================================================================
 * ComPrimitive Lifecycle, ExpectedResponse Matching & J1850 Framing
 * ========================================================================= */
static void RecordFinishedCoP(PDU_CONN_STATE *c, UNUM32 hCoP, T_PDU_STATUS finalState)
{
    UNUM32 idx;
    UNUSED(c);
    if (hCoP == 0 || hCoP == PDU_HANDLE_UNDEF) return;
    idx = g.FinishedRingIdx % FINISHED_COP_RING_SZ;
    g.FinishedRing[idx].hCoP = hCoP;
    g.FinishedRing[idx].FinalState = finalState;
    g.FinishedRingIdx++;
}

static int LookupFinishedCoP(PDU_CONN_STATE *c, UNUM32 hCoP, T_PDU_STATUS *pState)
{
    UNUM32 i;
    UNUSED(c);
    if (hCoP == 0 || hCoP == PDU_HANDLE_UNDEF) return 0;
    for (i = 0; i < FINISHED_COP_RING_SZ; i++) {
        if (g.FinishedRing[i].hCoP == hCoP) {
            if (pState) *pState = g.FinishedRing[i].FinalState;
            return 1;
        }
    }
    return 0;
}

static void FreeCoPSlot(COP_SLOT *cop)
{
    UNUM32 i;
    if (!cop) return;
    if (cop->pCoPData) {
        free(cop->pCoPData);
        cop->pCoPData = NULL;
    }
    if (cop->pExpResp) {
        for (i = 0; i < cop->NumExpResp; i++) {
            if (cop->pExpResp[i].pMaskData) free(cop->pExpResp[i].pMaskData);
            if (cop->pExpResp[i].pPatternData) free(cop->pExpResp[i].pPatternData);
            if (cop->pExpResp[i].pUniqueRespIds) free(cop->pExpResp[i].pUniqueRespIds);
        }
        free(cop->pExpResp);
        cop->pExpResp = NULL;
    }
    memset(cop, 0, sizeof(COP_SLOT));
}

static void CancelAllCoPs(PDU_CONN_STATE *c, int emitEvents, CB_BATCH *cbs)
{
    int i;
    if (!c) return;
    for (i = 0; i < MAX_COPS_PER_CLL; i++) {
        COP_SLOT *cop = &c->CoPs[i];
        if (!cop->InUse) continue;
        RecordFinishedCoP(c, cop->hCoP, PDU_COPST_CANCELLED);
        if (emitEvents) {
            PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_CANCELLED, cbs);
        }
        FreeCoPSlot(cop);
    }
}

/* 11.1.4.18.2 - 11.1.4.18.5 Expected Response Matching (Ghidra FUN_10013f60 parity) */
static int MatchExpectedResponse(const COP_SLOT *cop, int rawMode, int checkUrid, UNUM32 urid,
                                 const UNUM8 *payload, UNUM32 payloadLen,
                                 UNUM32 *pAcceptanceId, UNUM32 *pResponseType)
{
    UNUM32 i, b, u;
    if (!cop) return 0;

    /* RawMode fallback when NumPossibleExpectedResponses == 0 */
    if (cop->NumExpResp == 0 || !cop->pExpResp) {
        if (rawMode) {
            if (pAcceptanceId) *pAcceptanceId = 0;
            if (pResponseType) *pResponseType = 0;
            return 1;
        }
        return 0;
    }

    for (i = 0; i < cop->NumExpResp; i++) {
        const PDU_EXP_RESP_DATA *er = &cop->pExpResp[i];
        int uridOk = 1;
        int bytesOk = 1;

        /* 11.1.4.18.2: Filter by pUniqueRespIds ONLY when Non-Raw URID table is active */
        if (checkUrid && er->NumUniqueRespIds > 0 && er->pUniqueRespIds) {
            uridOk = 0;
            for (u = 0; u < er->NumUniqueRespIds; u++) {
                if (er->pUniqueRespIds[u] == urid) {
                    uridOk = 1;
                    break;
                }
            }
            if (!uridOk) continue;
        }

        /* 11.1.4.18.3(a): If received bytes < NumMaskPatternBytes -> no match */
        if (payloadLen < er->NumMaskPatternBytes) {
            continue;
        }

        /* 11.1.4.18.3(b/c): Compare initial NumMaskPatternBytes using mask */
        if (er->NumMaskPatternBytes > 0 && er->pMaskData && er->pPatternData) {
            for (b = 0; b < er->NumMaskPatternBytes; b++) {
                if ((payload[b] & er->pMaskData[b]) != (er->pPatternData[b] & er->pMaskData[b])) {
                    bytesOk = 0;
                    break;
                }
            }
        }

        if (bytesOk) {
            if (pAcceptanceId) *pAcceptanceId = er->AcceptanceId;
            if (pResponseType) *pResponseType = er->ResponseType;
            return 1;
        }
    }
    return 0;
}

/* Build J2534 VPW TX frame (RawMode vs Non-Raw Mode 9.2.6.3.5 / Ghidra FUN_10020870) */
static int BuildVpwTxMsg(PDU_CONN_STATE *c, const CP_SNAPSHOT *snap,
                         const UNUM8 *data, UNUM32 len, PASSTHRU_MSG *outMsg)
{
    UNUM32 pos = 0;
    if (!c || !outMsg) return 0;
    memset(outMsg, 0, sizeof(PASSTHRU_MSG));
    outMsg->ProtocolID = J2534_J1850VPW;
    outMsg->TxFlags = 0;

    if (c->RawMode || snap->HeaderFormatJ1850 == 0) {
        if (len > J2534_MAX_DATA_SIZE) return 0;
        if (len > 0 && data) memcpy(outMsg->Data, data, len);
        outMsg->DataSize = len;
        return 1;
    }

    /* Non-Raw Mode: construct J1850 header from ComParams */
    if (snap->HeaderFormatJ1850 == 1) {
        if (len + 1 > J2534_MAX_DATA_SIZE) return 0;
        outMsg->Data[pos++] = (snap->RequestAddrMode == 2) ? snap->FuncReqHdr : snap->PhysReqHdr;
    } else if (snap->HeaderFormatJ1850 == 2) {
        if (len + 2 > J2534_MAX_DATA_SIZE) return 0;
        outMsg->Data[pos++] = (snap->RequestAddrMode == 2) ? snap->FuncReqHdr : snap->PhysReqHdr;
        outMsg->Data[pos++] = (snap->RequestAddrMode == 2) ? snap->FuncReqTgt : snap->PhysReqTgt;
    } else {
        /* Default 3-byte J1850 header (CP_HeaderFormatJ1850 == 3) */
        if (len + 3 > J2534_MAX_DATA_SIZE) return 0;
        outMsg->Data[pos++] = (snap->RequestAddrMode == 2) ? snap->FuncReqHdr : snap->PhysReqHdr;
        outMsg->Data[pos++] = (snap->RequestAddrMode == 2) ? snap->FuncReqTgt : snap->PhysReqTgt;
        outMsg->Data[pos++] = snap->TesterSrcAddr;
    }

    if (len > 0 && data) {
        memcpy(&outMsg->Data[pos], data, len);
        pos += len;
    }
    outMsg->DataSize = pos;
    return 1;
}

static void FormatHexPreview(const UNUM8 *data, UNUM32 len, char *outBuf, size_t outSz)
{
    UNUM32 n = (len > 12) ? 12 : len;
    UNUM32 k;
    size_t pos = 0;
    if (!outBuf || outSz == 0) return;
    outBuf[0] = '\0';
    for (k = 0; k < n && (pos + 4) < outSz; k++) {
        pos += (size_t)sprintf(outBuf + pos, (k == 0) ? "%02X" : " %02X", data[k]);
    }
    if (len > 12 && (pos + 4) < outSz) {
        strcpy(outBuf + pos, "...");
    }
}

/* Execute one transmit cycle for a CoP (called under GlobalLock) */
static long TransmitCoPFrame(PDU_CONN_STATE *c, COP_SLOT *cop)
{
    PASSTHRU_MSG tx;
    char hexBuf[64];
    unsigned long numMsgs = 1;
    long ret;

    /* Auxiliary non-VPW GM links (e.g. HS-CAN / SW-CAN probe on non-CAN vehicle): never touch VPW bus! */
    if (c->BusTypeId != BUSTYPE_J1850_VPW) {
        logmsg("TX aux non-VPW CLL=%u bus=0x%X hCoP=%u skipped (no physical transceiver)",
            c->hCLL, c->BusTypeId, cop->hCoP);
        cop->TxMsgDoneTimestampUs = GetTimestampUs();
        return J2534_STATUS_NOERROR;
    }

    if (!g.VpwChannelOpen || g.VpwChannelID == (unsigned long)-1 || !g.pfWriteMsgs) {
        return -1;
    }
    if (!BuildVpwTxMsg(c, &cop->Snap, cop->pCoPData, cop->CoPDataSize, &tx)) {
        return -1;
    }

    FormatHexPreview(tx.Data, (UNUM32)tx.DataSize, hexBuf, sizeof(hexBuf));
    logmsg("TX CLL=%u hCoP=%u len=%lu [%s]", c->hCLL, cop->hCoP, tx.DataSize, hexBuf);

    ret = g.pfWriteMsgs(g.VpwChannelID, &tx, &numMsgs, 500);
    logmsg("TX pfWriteMsgs ret=%ld numMsgs=%lu", ret, numMsgs);
    if (ret == J2534_STATUS_NOERROR) {
        pdu_u64 txDone64 = GetTimestampUs64();
        cop->TxMsgDoneTimestampUs = GetTimestampUs();
        g.LastVpwTxDoneUs = txDone64;
        c->TxCount++;
        c->LastTxHdr = (tx.DataSize > 0) ? tx.Data[0] : 0;
        c->LastTxDst = (tx.DataSize > 1) ? tx.Data[1] : 0;
        c->LastTxSid = (tx.DataSize > 3) ? tx.Data[3] : 0;
        c->LastTxUs = txDone64;
    }
    return ret;
}

/* Process pending IDLE/WAITING CoPs and timeouts (called under GlobalLock) */
static void StepCllPrimitives(PDU_CONN_STATE *c, pdu_u64 nowUs, CB_BATCH *cbs)
{
    int i;
    int txBlocked;

    if (!c || !c->InUse || c->CllState == PDU_CLLST_OFFLINE) return;

    txBlocked = c->TxQueueSuspended ||
                (g.LockedTxCLL != 0 && g.LockedTxCLL != c->hCLL);

    /* 1. Handle Tester Present if COMM_STARTED and enabled (Table 4 & 9.2.6.3.2(e)) */
    if (c->BusTypeId == BUSTYPE_J1850_VPW && !txBlocked && !c->RawMode && c->CllState == PDU_CLLST_COMM_STARTED) {
        UNUM32 tpEnable = CpBuffer_GetU32(&c->ActiveCP, CP_TesterPresentHandling, 0);
        if (tpEnable != 0 && nowUs >= c->NextTesterPresentUs) {
            PDU_PARAM_ITEM *tpMsgIt = CpBuffer_Find(&c->ActiveCP, CP_TesterPresentMessage);
            UNUM32 tpIntervalUs = CpBuffer_GetU32(&c->ActiveCP, CP_TesterPresentTime, 3000000UL);
            if (tpMsgIt && tpMsgIt->ComParamDataType == PDU_PT_BYTEFIELD && tpMsgIt->pComParamData) {
                PDU_PARAM_BYTEFIELD_DATA *bf = (PDU_PARAM_BYTEFIELD_DATA *)tpMsgIt->pComParamData;
                if (bf->ParamActLen > 0 && bf->pDataArray && g.VpwChannelOpen && g.pfWriteMsgs) {
                    CP_SNAPSHOT tpSnap;
                    PASSTHRU_MSG tx;
                    unsigned long num = 1;
                    BuildCpSnapshot(&tpSnap, &c->WorkingCP, &c->ActiveCP, 0);
                    if (CpBuffer_GetU32(&c->ActiveCP, CP_TesterPresentAddrMode, 1) == 1) {
                        tpSnap.RequestAddrMode = 2; /* Functional */
                    }
                    if (BuildVpwTxMsg(c, &tpSnap, bf->pDataArray, bf->ParamActLen, &tx)) {
                        g.pfWriteMsgs(g.VpwChannelID, &tx, &num, 50);
                    }
                }
            }
            c->NextTesterPresentUs = nowUs + (tpIntervalUs > 0 ? tpIntervalUs : 3000000UL);
        }
    }

    /* 2. Check active EXECUTING / WAITING CoPs for RX timeouts & periodic intervals */
    for (i = 0; i < MAX_COPS_PER_CLL; i++) {
        COP_SLOT *cop = &c->CoPs[i];
        if (!cop->InUse) continue;

        /* DELAY completion */
        if (cop->CoPType == PDU_COPT_DELAY && cop->State == PDU_COPST_EXECUTING) {
            if (nowUs >= cop->NextActionUs) {
                RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                FreeCoPSlot(cop);
            }
            continue;
        }

        /* RX timeout check on WaitingForRx (including Annex I.1.4 RC23 / RC21 re-request) */
        if (cop->WaitingForRx && cop->RxDeadlineUs > 0 && nowUs >= cop->RxDeadlineUs) {
            if ((cop->Rc23WaitingReReq || cop->Rc21WaitingReReq) &&
                !txBlocked && cop->CoPDataSize > 0 && cop->pCoPData) {
                int timedOut = 0;
                if (cop->Rc23WaitingReReq) {
                    UNUM32 rc23Hdl = CpBuffer_GetU32(&c->ActiveCP, CP_RC23Handling, 0);
                    UNUM32 rc23CompUs = CpBuffer_GetU32(&c->ActiveCP, CP_RC23CompletionTimeout, 25000000UL);
                    if (rc23Hdl == 1 && cop->HasRc23Start && rc23CompUs > 0 &&
                        (nowUs - cop->Rc23FirstNegUs) >= rc23CompUs) {
                        timedOut = 1;
                    }
                }
                if (cop->Rc21WaitingReReq) {
                    UNUM32 rc21Hdl = CpBuffer_GetU32(&c->ActiveCP, CP_RC21Handling, 0);
                    UNUM32 rc21CompUs = CpBuffer_GetU32(&c->ActiveCP, CP_RC21CompletionTimeout, 25000000UL);
                    if (rc21Hdl == 1 && cop->HasRc21Start && rc21CompUs > 0 &&
                        (nowUs - cop->Rc21FirstNegUs) >= rc21CompUs) {
                        timedOut = 1;
                    }
                }
                if (!timedOut) {
                    /* Annex I.1.4.3(c): Re-request service after RC23/RC21 timer expires */
                    logmsg("RC23/RC21 re-request CLL=%u hCoP=%u", c->hCLL, cop->hCoP);
                    cop->Rc23WaitingReReq = 0;
                    cop->Rc23NegCount = 0;
                    cop->Rc21WaitingReReq = 0;
                    TransmitCoPFrame(c, cop);
                    cop->WaitingForRx = 1;
                    cop->RxDeadlineUs = nowUs + (cop->Snap.P2MaxUs > 0 ? cop->Snap.P2MaxUs : ((pdu_u64)100000));
                    if (c->BusTypeId == BUSTYPE_J1850_VPW && g.hRxWakeEvent) SetEvent(g.hRxWakeEvent);
                    continue;
                }
                /* Annex I.1.4.3(b): Completion timeout reached -> emit RX_TIMEOUT even if other ECUs answered */
                cop->Rc23WaitingReReq = 0;
                cop->Rc23NegCount = 0;
                cop->Rc21WaitingReReq = 0;
                PushCllErrorEvent(c, cop->hCoP, cop->pCoPTag, PDU_ERR_EVT_RX_TIMEOUT, 0, cbs);
                RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                FreeCoPSlot(cop);
                continue;
            }

            cop->WaitingForRx = 0;

            if (cop->NumReceiveCycles == -2) {
                /* Table 9 IS-MULTIPLE (-2): >=1 response finishes with NO error; 0 responses -> RX_TIMEOUT */
                if (cop->RecvCount == 0) {
                    PushCllErrorEvent(c, cop->hCoP, cop->pCoPTag, PDU_ERR_EVT_RX_TIMEOUT, 0, cbs);
                }
            } else if (cop->NumReceiveCycles == -1) {
                /* CyclicRespTimeout expired -> transition to FINISHED (Table 9) */
            } else {
                /* Finite NumReceiveCycles not reached before P2Max -> RX_TIMEOUT */
                if (cop->RecvCount < cop->NumReceiveCycles) {
                    PushCllErrorEvent(c, cop->hCoP, cop->pCoPTag, PDU_ERR_EVT_RX_TIMEOUT, 0, cbs);
                }
            }

            /* Check if periodic send continues (Table 6 & Table 9) */
            if (cop->NumSendCycles == -1 ||
                (cop->NumSendCycles > 1 && cop->SendCyclesDone < cop->NumSendCycles)) {
                cop->State = PDU_COPST_WAITING;
                PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_WAITING, cbs);
                cop->NextActionUs = nowUs + ((pdu_u64)cop->TimeMs * ((pdu_u64)1000));
            } else {
                if (cop->CoPType == PDU_COPT_STARTCOMM && c->CllState != PDU_CLLST_COMM_STARTED) {
                    c->CllState = PDU_CLLST_COMM_STARTED;
                    c->NextTesterPresentUs = nowUs;
                    PushCllStatusEvent(c, PDU_HANDLE_UNDEF, NULL, PDU_CLLST_COMM_STARTED, cbs);
                }
                RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                FreeCoPSlot(cop);
            }
            continue;
        }

        /* Periodic WAITING -> next send cycle */
        if (cop->State == PDU_COPST_WAITING && !txBlocked && nowUs >= cop->NextActionUs) {
            long txRet;
            cop->State = PDU_COPST_EXECUTING;
            if (!c->SuppressExecuting) {
                PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_EXECUTING, cbs);
            }
            cop->RecvCount = 0;
            txRet = TransmitCoPFrame(c, cop);
            cop->SendCyclesDone++;

            if (txRet != J2534_STATUS_NOERROR) {
                PushCllErrorEvent(c, cop->hCoP, cop->pCoPTag,
                    (txRet == J2534_ERR_DEVICE_NOT_CONNECTED) ? PDU_ERR_EVT_LOST_COMM_TO_VCI : PDU_ERR_EVT_TX_ERROR,
                    (UNUM32)txRet, cbs);
            }

            if (cop->NumReceiveCycles == 0) {
                if (cop->NumSendCycles == -1 || cop->SendCyclesDone < cop->NumSendCycles) {
                    cop->State = PDU_COPST_WAITING;
                    PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_WAITING, cbs);
                    cop->NextActionUs = nowUs + ((pdu_u64)cop->TimeMs * ((pdu_u64)1000));
                } else {
                    RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                    PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                    FreeCoPSlot(cop);
                }
            } else {
                UNUM32 toUs = (cop->NumReceiveCycles == -1) ? cop->Snap.CyclicRespTimeoutUs : cop->Snap.P2MaxUs;
                cop->WaitingForRx = 1;
                cop->RxDeadlineUs = (toUs > 0) ? (nowUs + toUs) : 0;
            }
            continue;
        }

        /* Start IDLE primitives */
        if (cop->State == PDU_COPST_IDLE) {
            if (cop->CoPType == PDU_COPT_UPDATEPARAM) {
                cop->State = PDU_COPST_EXECUTING;
                if (!c->SuppressExecuting) {
                    PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_EXECUTING, cbs);
                }
                PromoteWorkingComParams(c, cbs);
                Cll_SyncURID(c);
                if (c->BusTypeId == BUSTYPE_J1850_VPW) {
                    EnsureHardwarePassAllFilter();
                }
                if (c->CllState == PDU_CLLST_COMM_STARTED &&
                    CpBuffer_GetU32(&c->ActiveCP, CP_TesterPresentHandling, 0) != 0) {
                    c->NextTesterPresentUs = nowUs; /* Table 4 NOTE 1: send immediately */
                }
                RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                FreeCoPSlot(cop);
                continue;
            }

            if (cop->CoPType == PDU_COPT_RESTORE_PARAM) {
                cop->State = PDU_COPST_EXECUTING;
                if (!c->SuppressExecuting) {
                    PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_EXECUTING, cbs);
                }
                CpBuffer_Copy(&c->WorkingCP, &c->ActiveCP, 0);
                RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                FreeCoPSlot(cop);
                continue;
            }

            if (cop->CoPType == PDU_COPT_DELAY) {
                if (txBlocked) continue;
                cop->State = PDU_COPST_EXECUTING;
                if (!c->SuppressExecuting) {
                    PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_EXECUTING, cbs);
                }
                if (cop->TimeMs == 0) {
                    RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                    PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                    FreeCoPSlot(cop);
                } else {
                    cop->NextActionUs = nowUs + ((pdu_u64)cop->TimeMs * ((pdu_u64)1000));
                }
                continue;
            }

            if (cop->CoPType == PDU_COPT_STOPCOMM) {
                UNUM32 myHandle = cop->hCoP;
                void *myTag = cop->pCoPTag;
                int j;

                if (txBlocked) continue;
                cop->State = PDU_COPST_EXECUTING;
                if (!c->SuppressExecuting) {
                    PushCllStatusEvent(c, myHandle, myTag, PDU_COPST_EXECUTING, cbs);
                }
                if (cop->NumSendCycles != 0 && cop->CoPDataSize > 0 && cop->pCoPData) {
                    TransmitCoPFrame(c, cop);
                }

                /* Table 8: Cancel all other queued/executing ComPrimitives & return CLL to ONLINE */
                for (j = 0; j < MAX_COPS_PER_CLL; j++) {
                    if (j == i || !c->CoPs[j].InUse) continue;
                    RecordFinishedCoP(c, c->CoPs[j].hCoP, PDU_COPST_CANCELLED);
                    PushCllStatusEvent(c, c->CoPs[j].hCoP, c->CoPs[j].pCoPTag, PDU_COPST_CANCELLED, cbs);
                    FreeCoPSlot(&c->CoPs[j]);
                }

                if (c->CllState != PDU_CLLST_ONLINE) {
                    c->CllState = PDU_CLLST_ONLINE;
                    PushCllStatusEvent(c, PDU_HANDLE_UNDEF, NULL, PDU_CLLST_ONLINE, cbs);
                }
                RecordFinishedCoP(c, myHandle, PDU_COPST_FINISHED);
                PushCllStatusEvent(c, myHandle, myTag, PDU_COPST_FINISHED, cbs);
                FreeCoPSlot(cop);
                continue;
            }

            if (cop->CoPType == PDU_COPT_STARTCOMM) {
                if (cop->NumSendCycles != 0 && txBlocked) continue;
                cop->State = PDU_COPST_EXECUTING;
                if (!c->SuppressExecuting) {
                    PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_EXECUTING, cbs);
                }

                if (cop->NumSendCycles != 0 && cop->CoPDataSize > 0 && cop->pCoPData) {
                    long txRet = TransmitCoPFrame(c, cop);
                    cop->SendCyclesDone = 1;
                    if (txRet != J2534_STATUS_NOERROR) {
                        PushCllErrorEvent(c, cop->hCoP, cop->pCoPTag, PDU_ERR_EVT_TX_ERROR, (UNUM32)txRet, cbs);
                    }
                    if (cop->NumReceiveCycles != 0) {
                        cop->WaitingForRx = 1;
                        cop->RxDeadlineUs = (cop->Snap.P2MaxUs > 0) ? (nowUs + cop->Snap.P2MaxUs) : (nowUs + ((pdu_u64)100000));
                        continue;
                    }
                }

                if (c->CllState != PDU_CLLST_COMM_STARTED) {
                    c->CllState = PDU_CLLST_COMM_STARTED;
                    c->NextTesterPresentUs = nowUs;
                    PushCllStatusEvent(c, PDU_HANDLE_UNDEF, NULL, PDU_CLLST_COMM_STARTED, cbs);
                }
                RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                FreeCoPSlot(cop);
                continue;
            }

            if (cop->CoPType == PDU_COPT_SENDRECV) {
                /* Case A: Receive-Only (NumSendCycles == 0, NumReceiveCycles != 0) — 9.2.5 / 9.4.13 note: RX is NOT blocked by TX locks! */
                if (cop->NumSendCycles == 0) {
                    cop->State = PDU_COPST_EXECUTING;
                    cop->InRecvOnlyMode = 1;
                    if (!c->SuppressExecuting) {
                        PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_EXECUTING, cbs);
                    }
                    if (cop->NumReceiveCycles == 0) {
                        RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                        PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                        FreeCoPSlot(cop);
                    } else if (cop->NumReceiveCycles == -1) {
                        /* Infinite receive: only arm timer if CP_CyclicRespTimeout > 0 */
                        cop->WaitingForRx = (cop->Snap.CyclicRespTimeoutUs > 0) ? 1 : 0;
                        cop->RxDeadlineUs = (cop->Snap.CyclicRespTimeoutUs > 0) ? (nowUs + cop->Snap.CyclicRespTimeoutUs) : 0;
                        if (c->BusTypeId == BUSTYPE_J1850_VPW && g.hRxWakeEvent) SetEvent(g.hRxWakeEvent);
                    } else {
                        UNUM32 toUs = cop->Snap.P2MaxUs;
                        if (c->BusTypeId != BUSTYPE_J1850_VPW && (toUs == 0 || toUs > 50000UL)) toUs = 50000UL;
                        cop->WaitingForRx = (toUs > 0) ? 1 : 0;
                        cop->RxDeadlineUs = (toUs > 0) ? (nowUs + toUs) : 0;
                        if (c->BusTypeId == BUSTYPE_J1850_VPW && g.hRxWakeEvent) SetEvent(g.hRxWakeEvent);
                    }
                    continue;
                }

                /* Case B & C: Send-Only (NumRecv == 0) or Send-and-Receive (NumRecv != 0) */
                if (txBlocked) continue;

                cop->State = PDU_COPST_EXECUTING;
                if (!c->SuppressExecuting) {
                    PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_EXECUTING, cbs);
                }

                {
                    long txRet = TransmitCoPFrame(c, cop);
                    cop->SendCyclesDone++;

                    if (txRet != J2534_STATUS_NOERROR) {
                        PushCllErrorEvent(c, cop->hCoP, cop->pCoPTag,
                            (txRet == J2534_ERR_DEVICE_NOT_CONNECTED) ? PDU_ERR_EVT_LOST_COMM_TO_VCI : PDU_ERR_EVT_TX_ERROR,
                            (UNUM32)txRet, cbs);
                        RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                        PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                        FreeCoPSlot(cop);
                        continue;
                    }
                }

                if (cop->NumReceiveCycles == 0) {
                    /* Table 9 SEND ONLY: never steals RX frames; finishes immediately if all send cycles done! */
                    if (cop->NumSendCycles == -1 || cop->SendCyclesDone < cop->NumSendCycles) {
                        cop->State = PDU_COPST_WAITING;
                        PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_WAITING, cbs);
                        cop->NextActionUs = nowUs + ((pdu_u64)cop->TimeMs * ((pdu_u64)1000));
                    } else {
                        RecordFinishedCoP(c, cop->hCoP, PDU_COPST_FINISHED);
                        PushCllStatusEvent(c, cop->hCoP, cop->pCoPTag, PDU_COPST_FINISHED, cbs);
                        FreeCoPSlot(cop);
                    }
                } else {
                    UNUM32 toUs = (cop->NumReceiveCycles == -1 && cop->Snap.CyclicRespTimeoutUs > 0)
                        ? cop->Snap.CyclicRespTimeoutUs
                        : cop->Snap.P2MaxUs;
                    if (c->BusTypeId != BUSTYPE_J1850_VPW && (toUs == 0 || toUs > 50000UL)) toUs = 50000UL;
                    cop->WaitingForRx = 1;
                    cop->RxDeadlineUs = (toUs > 0) ? (nowUs + toUs) : (nowUs + ((pdu_u64)100000));
                    if (c->BusTypeId == BUSTYPE_J1850_VPW && g.hRxWakeEvent) SetEvent(g.hRxWakeEvent);
                }
            }
        }
    }
}

/* Dispatch one received J2534 message onto a CLL (called under GlobalLock).
 * Returns 1 if a PDU_IT_RESULT event was queued onto c->EvtQ, 0 if filtered/dropped. */
static int DispatchRxToCll(PDU_CONN_STATE *c, const PASSTHRU_MSG *msg, pdu_u64 nowUs,
                           CB_BATCH *cbs, int *pChatterDropped)
{
    int isEcho;
    int checkUrid;
    int pass;
    int i;
    int isDiagHdr;
    UNUM32 urid = PDU_ID_UNDEF;
    UNUM8 testerAddr;
    UNUM32 hdrBytes = 0;
    const UNUM8 *payloadPtr;
    UNUM32 payloadLen;
    COP_SLOT *boundCop = NULL;
    UNUM32 matchedAccId = 0;
    UNUM32 matchedRespType = 0;
    PDU_RESULT_DATA *res;
    PDU_EVENT_ITEM *ev;
    char hexBuf[64];

    if (!c || !c->InUse || c->CllState == PDU_CLLST_OFFLINE) return 0;
    if (!msg || msg->DataSize == 0) return 0;

    testerAddr = (UNUM8)(CpBuffer_GetU32(&c->ActiveCP, CP_TesterSourceAddress, 0xF1UL) & 0xFF);
    isDiagHdr = IsVpwDiagnosticOrTesterFrame(msg->Data, (UNUM32)msg->DataSize, testerAddr);

    /* smj2534.dll marks transmit echoes strictly via TX_MSG_TYPE (0x01) */
    isEcho = (msg->RxStatus & TX_MSG_TYPE) != 0;
    if (isEcho) {
        UNUM32 lb = CpBuffer_GetU32(&c->ActiveCP, CP_Loopback, g.PhysLoopback);
        UNUM32 txInd = CpBuffer_GetU32(&c->ActiveCP, CP_TransmitIndEnable, g.PhysTransmitInd);
        if (!lb && !txInd) return 0;
    } else {
        /* 9.5.13: Pass/Block filters apply to received messages, not indications/loopbacks */
        if (!Cll_PassSoftwareFilters(c, msg)) {
            if (isDiagHdr) {
                logmsg("RX DROP (swFilter) CLL=%u len=%lu [%02X %02X %02X %02X]",
                    c->hCLL, msg->DataSize, msg->Data[0], msg->Data[1], msg->Data[2], msg->Data[3]);
            }
            return 0;
        }
        /* Context-aware Class 2 chatter filter (passes SOH/status in passive & 0x49 functional modes;
         * blocks unsolicited chatter during 0x6C diagnostic sessions and menu idle) */
        if (!ShouldAcceptVpwRxFrame(c, msg, nowUs, testerAddr, isDiagHdr)) {
            if (pChatterDropped) *pChatterDropped = 1;
            return 0;
        }
    }

    if (!isEcho && !MatchURID(c, msg->Data, (UNUM32)msg->DataSize, testerAddr, &urid)) {
        if (isDiagHdr) {
            logmsg("RX DROP (URID) CLL=%u len=%lu [%02X %02X %02X %02X]",
                c->hCLL, msg->DataSize, msg->Data[0], msg->Data[1], msg->Data[2], msg->Data[3]);
        }
        return 0;
    }

    if (!c->RawMode) {
        UNUM32 hf = CpBuffer_GetU32(&c->ActiveCP, CP_HeaderFormatJ1850, 3UL);
        if (hf <= 3 && msg->DataSize > hf) {
            hdrBytes = hf;
        } else if (msg->DataSize >= 3) {
            hdrBytes = 3;
        }
    }
    payloadPtr = msg->Data + hdrBytes;
    payloadLen = (UNUM32)msg->DataSize - hdrBytes;
    checkUrid = (!c->RawMode && c->ActiveURID.NumEntries > 0) ? 1 : 0;

    /*
     * Table 9 & 9.4.28.7.2(c) Binding Priority:
     * Pass 0: Active SendRecv / StartComm CoPs (NumSendCycles != 0, NumReceiveCycles != 0, !InRecvOnlyMode)
     * Pass 1: Active RecvOnly CoPs (NumSendCycles == 0 or InRecvOnlyMode, NumReceiveCycles != 0)
     */
    for (pass = 0; pass < 2 && !boundCop; pass++) {
        for (i = 0; i < MAX_COPS_PER_CLL; i++) {
            COP_SLOT *cop = &c->CoPs[i];
            int isRecvOnlySlot;
            if (!cop->InUse || cop->State != PDU_COPST_EXECUTING) continue;
            if (cop->NumReceiveCycles == 0) continue; /* NEVER bind RX to SendOnly! */
            if (cop->CoPType != PDU_COPT_SENDRECV && cop->CoPType != PDU_COPT_STARTCOMM) continue;

            isRecvOnlySlot = (cop->NumSendCycles == 0 || cop->InRecvOnlyMode);
            if ((pass == 0 && isRecvOnlySlot) || (pass == 1 && !isRecvOnlySlot)) continue;

            if (MatchExpectedResponse(cop, c->RawMode, checkUrid, urid, payloadPtr, payloadLen,
                                      &matchedAccId, &matchedRespType)) {
                boundCop = cop;
                break;
            }
        }
    }

    if (!boundCop) {
        /* Annex I.1.4 fallback: bind 0x7F <SID> <0x23/0x21/0x78> to active SendRecv CoP with matching SID */
        if (!isEcho && !c->RawMode && payloadLen >= 3 && payloadPtr[0] == 0x7F &&
            (payloadPtr[2] == 0x23 || payloadPtr[2] == 0x21 || payloadPtr[2] == 0x78)) {
            for (i = 0; i < MAX_COPS_PER_CLL; i++) {
                COP_SLOT *cop = &c->CoPs[i];
                if (!cop->InUse || cop->State != PDU_COPST_EXECUTING || cop->NumReceiveCycles == 0) continue;
                if (cop->CoPDataSize >= 1 && cop->pCoPData && cop->pCoPData[0] == payloadPtr[1]) {
                    boundCop = cop;
                    break;
                }
            }
        }
    }

    if (!boundCop) {
        if (isDiagHdr && !isEcho) {
            FormatHexPreview(payloadPtr, payloadLen, hexBuf, sizeof(hexBuf));
            logmsg("RX DROP (noBoundCoP) CLL=%u len=%u [%s]", c->hCLL, payloadLen, hexBuf);
        }
        return 0; /* Table 9: Unbound messages are discarded */
    }

    /* Annex I.1.4.3(e): Functional addressing duplicate ECU suppression */
    if (!isEcho && !c->RawMode && msg->DataSize >= 3 && boundCop->Snap.RequestAddrMode == 2) {
        UNUM8 ecuSrc = msg->Data[2];
        UNUM32 k;
        for (k = 0; k < boundCop->FuncPosCount; k++) {
            if (boundCop->FuncPosEcus[k] == ecuSrc) {
                /* Already delivered positive response for this ECU; ignore duplicate pos or subsequent neg */
                return 0;
            }
        }
    }

    /* Negative Response 0x7F handling: RC78 (ResponsePending), RC23 (J1850 VPW Busy), RC21 (BusyRepeatRequest) */
    if (!isEcho && !c->RawMode && payloadLen >= 3 && payloadPtr[0] == 0x7F) {
        UNUM8 nrc = payloadPtr[2];
        if (nrc == 0x78) {
            UNUM32 rc78Hdl = CpBuffer_GetU32(&c->ActiveCP, CP_RC78Handling, 0);
            if (rc78Hdl != 0 && boundCop->WaitingForRx) {
                UNUM32 p2StarUs = CpBuffer_GetU32(&c->ActiveCP, CP_P2Star, 5000000UL);
                boundCop->RxDeadlineUs = nowUs + p2StarUs;
                return 0;
            }
        } else if (nrc == 0x23) {
            UNUM32 rc23Hdl = CpBuffer_GetU32(&c->ActiveCP, CP_RC23Handling, 0);
            if (rc23Hdl != 0) {
                UNUM32 reqUs = CpBuffer_GetU32(&c->ActiveCP, CP_RC23RequestTime, 1000000UL);
                UNUM32 waitUs;
                if (reqUs == 0 && c->BusTypeId == BUSTYPE_J1850_VPW) reqUs = 1000000UL;
                waitUs = (reqUs >= boundCop->Snap.P3MinUs) ? reqUs : boundCop->Snap.P3MinUs;

                if (!boundCop->HasRc23Start) {
                    boundCop->HasRc23Start = 1;
                    boundCop->Rc23FirstNegUs = nowUs;
                }
                if (!boundCop->Rc23WaitingReReq) {
                    /* Annex I.1.4.3(a/e): First ECU sets timer to max(CP_RC23RequestTime, CP_P3Min) */
                    boundCop->Rc23WaitingReReq = 1;
                    boundCop->WaitingForRx = 1;
                    boundCop->RxDeadlineUs = nowUs + waitUs;
                }
                if (msg->DataSize >= 3 && boundCop->Snap.RequestAddrMode == 2) {
                    UNUM8 ecuSrc = msg->Data[2];
                    UNUM32 k;
                    int exists = 0;
                    for (k = 0; k < boundCop->Rc23NegCount; k++) {
                        if (boundCop->Rc23NegEcus[k] == ecuSrc) { exists = 1; break; }
                    }
                    if (!exists && boundCop->Rc23NegCount < 16) {
                        boundCop->Rc23NegEcus[boundCop->Rc23NegCount++] = ecuSrc;
                    }
                }
                logmsg("RX RC23 CLL=%u hCoP=%u waitUs=%u", c->hCLL, boundCop->hCoP, waitUs);
                return 0;
            }
        } else if (nrc == 0x21) {
            UNUM32 rc21Hdl = CpBuffer_GetU32(&c->ActiveCP, CP_RC21Handling, 0);
            if (rc21Hdl != 0) {
                UNUM32 reqUs = CpBuffer_GetU32(&c->ActiveCP, CP_RC21RequestTime, 0);
                UNUM32 waitUs = (reqUs >= boundCop->Snap.P3MinUs) ? reqUs : boundCop->Snap.P3MinUs;
                if (waitUs == 0) waitUs = 55000UL;
                if (!boundCop->HasRc21Start) {
                    boundCop->HasRc21Start = 1;
                    boundCop->Rc21FirstNegUs = nowUs;
                }
                boundCop->Rc21WaitingReReq = 1;
                boundCop->WaitingForRx = 1;
                boundCop->RxDeadlineUs = nowUs + waitUs;
                logmsg("RX RC21 CLL=%u hCoP=%u waitUs=%u", c->hCLL, boundCop->hCoP, waitUs);
                return 0;
            }
        }
    } else if (!isEcho && !c->RawMode && msg->DataSize >= 3) {
        /* Positive response received: update Annex I.1.4(d/e) state */
        if (boundCop->Snap.RequestAddrMode == 2) {
            UNUM8 ecuSrc = msg->Data[2];
            UNUM32 k;
            if (boundCop->FuncPosCount < 16) {
                boundCop->FuncPosEcus[boundCop->FuncPosCount++] = ecuSrc;
            }
            for (k = 0; k < boundCop->Rc23NegCount; k++) {
                if (boundCop->Rc23NegEcus[k] == ecuSrc) {
                    UNUM32 rem = boundCop->Rc23NegCount - k - 1;
                    if (rem > 0) {
                        memmove(&boundCop->Rc23NegEcus[k], &boundCop->Rc23NegEcus[k + 1], rem);
                    }
                    boundCop->Rc23NegCount--;
                    break;
                }
            }
            if (boundCop->Rc23NegCount == 0) {
                boundCop->Rc23WaitingReReq = 0;
            }
        } else {
            boundCop->Rc23WaitingReReq = 0;
            boundCop->Rc21WaitingReReq = 0;
        }
    }

    /* Respect MaxRxBufferSize if set via PDU_IOCTL_SET_BUFFER_SIZE */
    if (c->MaxRxBufferSize > 0 && payloadLen > c->MaxRxBufferSize) {
        payloadLen = c->MaxRxBufferSize;
    }

    /* Construct PDU_RESULT_DATA (11.1.4.11.4 & Annex D.2) */
    res = (PDU_RESULT_DATA *)calloc(1, sizeof(PDU_RESULT_DATA));
    if (!res) return 0;

    res->RxFlag.NumFlagBytes = 4;
    res->RxFlag.pFlagData = (UNUM8 *)calloc(1, 4);
    if (!res->RxFlag.pFlagData) { free(res); return 0; }
    if (isEcho) {
        /* Table D.5 RxFlag byte 0 bit 1 = TX_INDICATION (0x02) */
        res->RxFlag.pFlagData[0] |= 0x02;
    }
    if (msg->RxStatus & RX_BREAK) {
        res->RxFlag.pFlagData[3] |= 0x04;
    }

    res->UniqueRespIdentifier = urid;
    res->AcceptanceId = matchedAccId;

    res->TimestampFlags.NumFlagBytes = 4;
    res->TimestampFlags.pFlagData = (UNUM8 *)calloc(1, 4);
    if (!res->TimestampFlags.pFlagData) {
        free(res->RxFlag.pFlagData);
        free(res);
        return 0;
    }
    res->StartMsgTimestamp = GetTimestampUs();
    res->TxMsgDoneTimestamp = boundCop->TxMsgDoneTimestampUs;
    /* Table D.7 TimestampFlag: Byte 0 Bit 6 (0x40) = StartMsgTimestamp, Bit 7 (0x80) = TxMsgDoneTimestamp */
    res->TimestampFlags.pFlagData[0] = 0x40;
    if (boundCop->TxMsgDoneTimestampUs != 0) {
        res->TimestampFlags.pFlagData[0] |= 0x80;
    }

    /* 11.1.4.12 PDU_EXTRA_INFO when ENABLE_EXTRA_INFO (TxFlag byte 0 bit 5 = 0x20) is set */
    if (boundCop->EnableExtraInfo && !c->RawMode && hdrBytes > 0) {
        PDU_EXTRA_INFO *ex = (PDU_EXTRA_INFO *)calloc(1, sizeof(PDU_EXTRA_INFO));
        if (ex) {
            ex->NumHeaderBytes = hdrBytes;
            ex->pHeaderBytes = (UNUM8 *)calloc(1, hdrBytes);
            if (ex->pHeaderBytes) {
                memcpy(ex->pHeaderBytes, msg->Data, hdrBytes);
            } else {
                ex->NumHeaderBytes = 0;
            }
            res->pExtraInfo = ex;
        }
    }

    res->NumDataBytes = payloadLen;
    if (payloadLen > 0) {
        res->pDataBytes = (UNUM8 *)calloc(1, payloadLen);
        if (!res->pDataBytes) {
            if (res->pExtraInfo) {
                if (res->pExtraInfo->pHeaderBytes) free(res->pExtraInfo->pHeaderBytes);
                if (res->pExtraInfo->pFooterBytes) free(res->pExtraInfo->pFooterBytes);
                free(res->pExtraInfo);
            }
            free(res->TimestampFlags.pFlagData);
            free(res->RxFlag.pFlagData);
            free(res);
            return 0;
        }
        memcpy(res->pDataBytes, payloadPtr, payloadLen);
    }

    ev = (PDU_EVENT_ITEM *)calloc(1, sizeof(PDU_EVENT_ITEM));
    if (!ev) {
        if (res->pDataBytes) free(res->pDataBytes);
        if (res->pExtraInfo) {
            if (res->pExtraInfo->pHeaderBytes) free(res->pExtraInfo->pHeaderBytes);
            if (res->pExtraInfo->pFooterBytes) free(res->pExtraInfo->pFooterBytes);
            free(res->pExtraInfo);
        }
        free(res->TimestampFlags.pFlagData);
        free(res->RxFlag.pFlagData);
        free(res);
        return 0;
    }

    ev->ItemType = PDU_IT_RESULT;
    ev->hCop = boundCop->hCoP;
    ev->pCoPTag = boundCop->pCoPTag;
    ev->Timestamp = res->StartMsgTimestamp;
    ev->pData = res;

    FormatHexPreview(payloadPtr, payloadLen, hexBuf, sizeof(hexBuf));
    logmsg("RX CLL=%u -> hCoP=%u URID=0x%08X AccId=%u len=%u [%s]",
        c->hCLL, boundCop->hCoP, urid, matchedAccId, payloadLen, hexBuf);

    QueueCllEvent(c, ev, cbs);

    if (isEcho) return 1;

    /* Update CoP receive counters & state machine (Table 9) */
    boundCop->RecvCount++;

    if (boundCop->NumReceiveCycles == -2) {
        /* IS-MULTIPLE (-2): reset P2Max unless another ECU still holds an active RC23 timer (I.1.4.3(e)) */
        pdu_u64 p2Next = nowUs + (boundCop->Snap.P2MaxUs > 0 ? boundCop->Snap.P2MaxUs : ((pdu_u64)100000));
        if (!boundCop->Rc23WaitingReReq || p2Next > boundCop->RxDeadlineUs) {
            boundCop->RxDeadlineUs = p2Next;
        }
    } else if (boundCop->NumReceiveCycles == -1) {
        /* IS-CYCLIC (-1): after first response on SendRecv, move to receive-only mode (Table 9) */
        boundCop->InRecvOnlyMode = 1;
        if (boundCop->Snap.CyclicRespTimeoutUs > 0) {
            boundCop->WaitingForRx = 1;
            boundCop->RxDeadlineUs = nowUs + boundCop->Snap.CyclicRespTimeoutUs;
        } else {
            boundCop->WaitingForRx = 0;
            boundCop->RxDeadlineUs = 0;
        }
    } else if (boundCop->RecvCount >= boundCop->NumReceiveCycles) {
        /* Reached expected finite response count */
        boundCop->WaitingForRx = 0;
        if (boundCop->NumSendCycles == -1 ||
            (boundCop->NumSendCycles > 1 && boundCop->SendCyclesDone < boundCop->NumSendCycles)) {
            boundCop->State = PDU_COPST_WAITING;
            PushCllStatusEvent(c, boundCop->hCoP, boundCop->pCoPTag, PDU_COPST_WAITING, cbs);
            boundCop->NextActionUs = nowUs + ((pdu_u64)boundCop->TimeMs * ((pdu_u64)1000));
        } else {
            if (boundCop->CoPType == PDU_COPT_STARTCOMM && c->CllState != PDU_CLLST_COMM_STARTED) {
                c->CllState = PDU_CLLST_COMM_STARTED;
                c->NextTesterPresentUs = nowUs;
                PushCllStatusEvent(c, PDU_HANDLE_UNDEF, NULL, PDU_CLLST_COMM_STARTED, cbs);
            }
            RecordFinishedCoP(c, boundCop->hCoP, PDU_COPST_FINISHED);
            PushCllStatusEvent(c, boundCop->hCoP, boundCop->pCoPTag, PDU_COPST_FINISHED, cbs);
            FreeCoPSlot(boundCop);
        }
    }
    return 1;
}

/* =========================================================================
 * Background Worker & RX Threads
 * ========================================================================= */
static unsigned __stdcall WorkerThreadProc(void *pArg)
{
    UNUSED(pArg);
    logmsg("WorkerThread STARTED");

    while (g.WorkerThreadRun) {
        CB_BATCH cbs;
        pdu_u64 nowUs;
        int i;

        if (g.hWorkerWakeEvent) {
            WaitForSingleObject(g.hWorkerWakeEvent, 5);
        } else {
            Sleep(5);
        }
        if (!g.WorkerThreadRun) break;

        cb_batch_init(&cbs);
        EnterCriticalSection(&g.GlobalLock);
        if (g.Constructed) {
            nowUs = GetTimestampUs64();
            for (i = 0; i < MAX_CONNECTIONS; i++) {
                if (g.Connections[i].InUse && g.Connections[i].CllState != PDU_CLLST_OFFLINE) {
                    StepCllPrimitives(&g.Connections[i], nowUs, &cbs);
                }
            }
        }
        LeaveCriticalSection(&g.GlobalLock);

        cb_batch_fire(&cbs);
    }

    logmsg("WorkerThread EXIT");
    return 0;
}

static int HasActiveVpwRxCoP(void)
{
    int i, j;
    for (i = 0; i < MAX_CONNECTIONS; i++) {
        const PDU_CONN_STATE *c = &g.Connections[i];
        if (!c->InUse || c->BusTypeId != BUSTYPE_J1850_VPW || c->CllState == PDU_CLLST_OFFLINE) {
            continue;
        }
        for (j = 0; j < MAX_COPS_PER_CLL; j++) {
            const COP_SLOT *cop = &c->CoPs[j];
            if (cop->InUse && cop->State == PDU_COPST_EXECUTING && cop->NumReceiveCycles != 0) {
                return 1;
            }
        }
    }
    return 0;
}

static unsigned __stdcall RxThreadProc(void *pArg)
{
    PASSTHRU_MSG msg;
    unsigned long statPolls = 0;
    unsigned long statRet0 = 0;
    unsigned long statEmpty = 0;
    unsigned long statTimeout = 0;
    unsigned long statOther = 0;
    long lastOtherRet = 0;
    unsigned long statRx = 0;
    unsigned long statDispatched = 0;
    unsigned long statChatter = 0;
    unsigned long statEcho = 0;
    unsigned long statInd = 0;
    pdu_u64 lastStatLogUs = GetTimestampUs64();
    pdu_u64 lastDispatchUs = 0;

    UNUSED(pArg);
    logmsg("RxThread STARTED");

    while (g.RxThreadRun) {
        unsigned long chanId;
        unsigned long numMsgs = 1;
        int recentTxHold = 0;
        int gotMsg = 0;
        long ret;
        pdu_u64 postReadUs;

        EnterCriticalSection(&g.GlobalLock);
        chanId = g.VpwChannelOpen ? g.VpwChannelID : (unsigned long)-1;
        if (chanId != (unsigned long)-1 && !HasActiveVpwRxCoP() && g.LastVpwTxDoneUs != 0) {
            pdu_u64 ageUs = GetTimestampUs64() - g.LastVpwTxDoneUs;
            if (ageUs < ((pdu_u64)75000)) {
                /* Hold hardware RX FIFO briefly after synchronous J2534 SendOnly TX so
                 * client's immediately-following RecvOnly CoP registration never misses ECU reply! */
                recentTxHold = 1;
            }
        }
        LeaveCriticalSection(&g.GlobalLock);

        if (chanId == (unsigned long)-1 || !g.pfReadMsgs) {
            Sleep(10);
            continue;
        }
        if (recentTxHold) {
            if (g.hRxWakeEvent) {
                WaitForSingleObject(g.hRxWakeEvent, 5);
            } else {
                Sleep(2);
            }
            continue;
        }

        msg.ProtocolID = J2534_J1850VPW;
        msg.RxStatus = 0;
        msg.TxFlags = 0;
        msg.Timestamp = 0;
        msg.DataSize = 0;
        msg.ExtraDataIndex = 0;
        memset(msg.Data, 0, 16);

        /* Request 1 message at a time (10 ms timeout):
         * 1) Returns J2534_STATUS_NOERROR immediately as soon as 1 VPW frame arrives
         *    instead of blocking up to 30 ms waiting for 16 frames and returning ERR_TIMEOUT (9).
         * 2) Minimizes smj2534.dll internal channel lock hold time during concurrent pfWriteMsgs. */
        ret = g.pfReadMsgs(chanId, &msg, &numMsgs, 10);
        if (!g.RxThreadRun) break;

        statPolls++;
        if (ret == J2534_STATUS_NOERROR) {
            statRet0++;
        } else if (ret == J2534_ERR_BUFFER_EMPTY) {
            statEmpty++;
        } else if (ret == J2534_ERR_TIMEOUT) {
            statTimeout++;
        } else {
            statOther++;
            lastOtherRet = ret;
        }

        /* SAE J2534-1 04.04 & smj2534 FUN_1002eb10: accept populated messages on
         * STATUS_NOERROR (0x00), partial ERR_TIMEOUT (0x09), or ERR_BUFFER_OVERFLOW (0x12) */
        gotMsg = ((ret == J2534_STATUS_NOERROR ||
                   ret == J2534_ERR_TIMEOUT ||
                   ret == J2534_ERR_BUFFER_OVERFLOW) &&
                  numMsgs > 0 &&
                  (msg.DataSize > 0 || (msg.RxStatus & (START_OF_MSG | RX_BREAK | TX_INDICATION)) != 0));

        postReadUs = GetTimestampUs64();
        if ((postReadUs - lastStatLogUs) >= ((pdu_u64)5000000)) {
            logmsg("RxThread stats: polls=%lu ret0=%lu empty=%lu to=%lu other=%lu(last=%ld) rx=%lu disp=%lu chatDrop=%lu echo=%lu ind=%lu",
                statPolls, statRet0, statEmpty, statTimeout, statOther, lastOtherRet,
                statRx, statDispatched, statChatter, statEcho, statInd);
            lastStatLogUs = postReadUs;
        }

        if (gotMsg) {
            CB_BATCH cbs;
            int i;
            int dispatchedAny = 0;
            int chatterDropped = 0;

            if ((msg.RxStatus & TX_MSG_TYPE) != 0) {
                statEcho++;
                if (statEcho <= 8) {
                    logmsg("RxThread: ECHO[%lu] ret=%ld rxSt=0x%lX len=%lu [%02X %02X %02X %02X]",
                        statEcho, ret, msg.RxStatus, msg.DataSize,
                        msg.DataSize > 0 ? msg.Data[0] : 0,
                        msg.DataSize > 1 ? msg.Data[1] : 0,
                        msg.DataSize > 2 ? msg.Data[2] : 0,
                        msg.DataSize > 3 ? msg.Data[3] : 0);
                }
            } else if (msg.DataSize > 0) {
                statRx++;
            } else {
                statInd++;
                if (statInd <= 8) {
                    logmsg("RxThread: IND[%lu] ret=%ld rxSt=0x%lX", statInd, ret, msg.RxStatus);
                }
            }

            if (msg.DataSize > 0) {
                /* Physical 10.4 kbps Class 2 VPW frame time is ~8.5-11 ms; if USB buffered multiple
                 * frames back-to-back (< 5 ms apart), pace delivery before acquiring GlobalLock
                 * so Tech2Win's emulated 16 MHz 68332 VCI RX FIFO never overflows! */
                if ((msg.RxStatus & TX_MSG_TYPE) == 0 && lastDispatchUs != 0) {
                    pdu_u64 sinceLastUs = GetTimestampUs64() - lastDispatchUs;
                    if (sinceLastUs < ((pdu_u64)5000)) {
                        Sleep(4);
                    }
                }

                cb_batch_init(&cbs);
                EnterCriticalSection(&g.GlobalLock);
                postReadUs = GetTimestampUs64();
                for (i = 0; i < MAX_CONNECTIONS; i++) {
                    if (g.Connections[i].InUse &&
                        g.Connections[i].BusTypeId == BUSTYPE_J1850_VPW &&
                        g.Connections[i].CllState != PDU_CLLST_OFFLINE) {
                        int chDrop = 0;
                        if (DispatchRxToCll(&g.Connections[i], &msg, postReadUs, &cbs, &chDrop)) {
                            dispatchedAny = 1;
                        }
                        if (chDrop) {
                            chatterDropped = 1;
                        }
                    }
                }
                LeaveCriticalSection(&g.GlobalLock);

                if (chatterDropped) {
                    statChatter++;
                }
                if (dispatchedAny) {
                    statDispatched++;
                    lastDispatchUs = GetTimestampUs64();
                }

                cb_batch_fire(&cbs);
            }
            continue;
        } else if (ret == J2534_ERR_BUFFER_EMPTY || ret == J2534_ERR_TIMEOUT ||
                   (ret == J2534_STATUS_NOERROR && numMsgs == 0)) {
            Sleep(2);
        } else if (ret == J2534_ERR_DEVICE_NOT_CONNECTED) {
            /* Table 3 Action 8: VCI lost communication */
            CB_BATCH cbs;
            int i;
            PDU_EVENT_ITEM *modEv;
            PDU_ERROR_DATA *modErr;

            logmsg("RxThread: J2534_ERR_DEVICE_NOT_CONNECTED (%ld)", ret);
            cb_batch_init(&cbs);
            EnterCriticalSection(&g.GlobalLock);
            for (i = 0; i < MAX_CONNECTIONS; i++) {
                PDU_CONN_STATE *c = &g.Connections[i];
                if (c->InUse && c->CllState != PDU_CLLST_OFFLINE) {
                    CancelAllCoPs(c, 1, &cbs);
                    c->CllState = PDU_CLLST_OFFLINE;
                    PushCllStatusEvent(c, PDU_HANDLE_UNDEF, NULL, PDU_CLLST_OFFLINE, &cbs);
                }
            }
            g.VpwOnlineCount = 0;
            g.ModLastError = PDU_ERR_EVT_LOST_COMM_TO_VCI;
            g.ModLastErrorTimestamp = GetTimestampUs();
            g.ModLastErrorExtra = (UNUM32)ret;

            modEv = (PDU_EVENT_ITEM *)calloc(1, sizeof(PDU_EVENT_ITEM));
            modErr = (PDU_ERROR_DATA *)calloc(1, sizeof(PDU_ERROR_DATA));
            if (modEv && modErr) {
                modErr->ErrorCodeId = PDU_ERR_EVT_LOST_COMM_TO_VCI;
                modErr->ExtraErrorInfoId = (UNUM32)ret;
                modEv->ItemType = PDU_IT_ERROR;
                modEv->hCop = PDU_HANDLE_UNDEF;
                modEv->Timestamp = g.ModLastErrorTimestamp;
                modEv->pData = modErr;
                QueueModuleEvent(modEv, &cbs);
            } else {
                if (modEv) free(modEv);
                if (modErr) free(modErr);
            }
            g.RxThreadRun = 0;
            LeaveCriticalSection(&g.GlobalLock);
            cb_batch_fire(&cbs);
            break;
        } else {
            char errDesc[256];
            errDesc[0] = '\0';
            if (g.pfGetLastError) {
                g.pfGetLastError(errDesc);
            }
            logmsg("RxThread: pfReadMsgs unexpected ret=%ld numMsgs=%lu err=\"%s\"", ret, numMsgs, errDesc);
            Sleep(10);
        }
    }

    logmsg("RxThread EXIT (polls=%lu ret0=%lu empty=%lu to=%lu other=%lu rx=%lu disp=%lu chatDrop=%lu echo=%lu ind=%lu)",
        statPolls, statRet0, statEmpty, statTimeout, statOther,
        statRx, statDispatched, statChatter, statEcho, statInd);
    FlushLogFileNow();
    return 0;
}

static void StartWorkerThread(void)
{
    if (g.hWorkerThread) return;
    if (!g.hWorkerWakeEvent) {
        g.hWorkerWakeEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    }
    g.WorkerThreadRun = 1;
    g.hWorkerThread = (HANDLE)_beginthreadex(NULL, 0, WorkerThreadProc, NULL, 0, NULL);
}

static void StopWorkerThread(void)
{
    HANDLE h = g.hWorkerThread;
    if (!h) return;
    g.WorkerThreadRun = 0;
    if (g.hWorkerWakeEvent) SetEvent(g.hWorkerWakeEvent);
    LeaveCriticalSection(&g.GlobalLock);
    WaitForSingleObject(h, 2000);
    EnterCriticalSection(&g.GlobalLock);
    CloseHandle(h);
    g.hWorkerThread = NULL;
    if (g.hWorkerWakeEvent) {
        CloseHandle(g.hWorkerWakeEvent);
        g.hWorkerWakeEvent = NULL;
    }
}

static void StartRxThreadGlobal(void)
{
    if (g.hRxThread) return;
    if (!g.hRxWakeEvent) {
        g.hRxWakeEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    }
    g.RxThreadRun = 1;
    g.hRxThread = (HANDLE)_beginthreadex(NULL, 0, RxThreadProc, NULL, 0, NULL);
}

static void StopRxThreadGlobal(void)
{
    HANDLE h = g.hRxThread;
    if (!h) return;
    g.RxThreadRun = 0;
    if (g.hRxWakeEvent) SetEvent(g.hRxWakeEvent);
    LeaveCriticalSection(&g.GlobalLock);
    WaitForSingleObject(h, 2000);
    EnterCriticalSection(&g.GlobalLock);
    CloseHandle(h);
    g.hRxThread = NULL;
    if (g.hRxWakeEvent) {
        CloseHandle(g.hRxWakeEvent);
        g.hRxWakeEvent = NULL;
    }
}

/* =========================================================================
 * J2534 Loader & Physical Channel Helpers
 * ========================================================================= */
/* Returns: 1 = opened OK, 0 = device unplugged (not fatal in PDUConstruct), -1 = DLL fatal, -2 = sharing violation */
static int LoadAndProbeJ2534(void)
{
    char jpath[MAX_PATH];
    char *slash;
    unsigned long devId = 0;
    long r = -1;

    strncpy(jpath, g.MdiPath, MAX_PATH - 1);
    jpath[MAX_PATH - 1] = '\0';
    slash = strrchr(jpath, '\\');
    if (slash) {
        strcpy(slash + 1, "smj2534.dll");
    } else {
        strcpy(jpath, "smj2534.dll");
    }

    LOG1("Attempting LoadLibraryA on %s", jpath);
    g.hJ2534Dll = LoadLibraryA(jpath);
    if (!g.hJ2534Dll) {
        /* Fallback to system PATH / registered smj2534.dll */
        g.hJ2534Dll = LoadLibraryA("smj2534.dll");
    }
    if (!g.hJ2534Dll) {
        LOG1("LoadLibraryA(smj2534.dll) FAILED err=%lu", GetLastError());
        return -1;
    }

#define RESOLVE_J2534(name, type, field) \
    do { \
        g.field = (type)GetProcAddress(g.hJ2534Dll, name); \
        if (!g.field) { \
            LOG1("Missing J2534 export %s", name); \
            FreeLibrary(g.hJ2534Dll); \
            g.hJ2534Dll = NULL; \
            return -1; \
        } \
    } while (0)

    RESOLVE_J2534("PassThruOpen",           FN_PassThruOpen,           pfOpen);
    RESOLVE_J2534("PassThruClose",          FN_PassThruClose,          pfClose);
    RESOLVE_J2534("PassThruConnect",        FN_PassThruConnect,        pfConnect);
    RESOLVE_J2534("PassThruDisconnect",     FN_PassThruDisconnect,     pfDisconnect);
    RESOLVE_J2534("PassThruReadMsgs",       FN_PassThruReadMsgs,       pfReadMsgs);
    RESOLVE_J2534("PassThruWriteMsgs",      FN_PassThruWriteMsgs,      pfWriteMsgs);
    RESOLVE_J2534("PassThruStartMsgFilter", FN_PassThruStartMsgFilter, pfStartFilter);
    RESOLVE_J2534("PassThruStopMsgFilter",  FN_PassThruStopMsgFilter,  pfStopFilter);
    RESOLVE_J2534("PassThruIoctl",          FN_PassThruIoctl,          pfIoctl);
    RESOLVE_J2534("PassThruGetLastError",   FN_PassThruGetLastError,   pfGetLastError);
#undef RESOLVE_J2534

    __try {
        r = g.pfOpen(NULL, &devId);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOG1("PassThruOpen raised SEH 0x%08lX", GetExceptionCode());
        FreeLibrary(g.hJ2534Dll);
        g.hJ2534Dll = NULL;
        return -1;
    }

    LOG1("PassThruOpen ret=%ld devId=%lu", r, devId);
    if (r == J2534_STATUS_NOERROR) {
        g.J2534DeviceID = devId;
        g.DeviceOpen = 1;
        return 1;
    }
    if (r == J2534_ERR_DEVICE_IN_USE || r == J2534_ERR_CHANNEL_IN_USE) {
        FreeLibrary(g.hJ2534Dll);
        g.hJ2534Dll = NULL;
        return -2;
    }
    /* 9.4.2.2(d): Succeed with NumEntries = 0 if no MVCI module hardware is detected */
    return 0;
}

static T_PDU_ERROR AcquireVpwPhysicalChannel(void)
{
    unsigned long chanId = 0;
    long ret;

    if (!g.DeviceOpen) {
        if (!g.pfOpen) return PDU_ERR_COMM_PC_TO_VCI_FAILED;
        ret = g.pfOpen(NULL, &g.J2534DeviceID);
        if (ret != J2534_STATUS_NOERROR) {
            return PDU_ERR_COMM_PC_TO_VCI_FAILED;
        }
        g.DeviceOpen = 1;
    }

    if (!g.VpwChannelOpen) {
        UNUM32 baud = (g.PhysBaudrate > 0) ? g.PhysBaudrate : BUSTYPE_J1850_VPW_BAUD;
        ret = g.pfConnect(g.J2534DeviceID, J2534_J1850VPW, 0, baud, &chanId);
        logmsg("AcquireVpwPhysicalChannel: pfConnect(baud=%u) ret=%ld chanId=%lu", baud, ret, chanId);
        if (ret != J2534_STATUS_NOERROR) {
            return (ret == J2534_ERR_DEVICE_NOT_CONNECTED)
                ? PDU_ERR_COMM_PC_TO_VCI_FAILED
                : PDU_ERR_FCT_FAILED;
        }
        g.VpwChannelID = chanId;
        g.VpwChannelOpen = 1;
        g.VpwPassAllFilterID = (unsigned long)-1;
        EnsureHardwarePassAllFilter();
        StartRxThreadGlobal();
    }

    g.VpwOnlineCount++;
    return PDU_STATUS_NOERROR;
}

static void ReleaseVpwPhysicalChannel(void)
{
    if (g.VpwOnlineCount > 0) {
        g.VpwOnlineCount--;
    }
    if (g.VpwOnlineCount == 0 && g.VpwChannelOpen) {
        StopRxThreadGlobal();
        if (g.VpwPassAllFilterID != (unsigned long)-1 && g.pfStopFilter) {
            g.pfStopFilter(g.VpwChannelID, g.VpwPassAllFilterID);
            g.VpwPassAllFilterID = (unsigned long)-1;
        }
        if (g.pfDisconnect) {
            g.pfDisconnect(g.VpwChannelID);
        }
        g.VpwChannelID = (unsigned long)-1;
        g.VpwChannelOpen = 0;
        logmsg("ReleaseVpwPhysicalChannel: J2534 VPW channel closed");
    }
}

/* =========================================================================
 * Connection Slot & Lock Management Helpers (1-based hCLL = 1..MAX_CONNECTIONS)
 * ========================================================================= */
static PDU_CONN_STATE *GetConn(UNUM32 hCLL)
{
    if (hCLL == 0 || hCLL == PDU_ID_UNDEF || hCLL == PDU_HANDLE_UNDEF) {
        return NULL;
    }
    if (hCLL > MAX_CONNECTIONS) {
        return NULL;
    }
    if (!g.Connections[hCLL - 1].InUse) {
        return NULL;
    }
    return &g.Connections[hCLL - 1];
}

static void AutoUnlockResourceForCll(PDU_CONN_STATE *c, CB_BATCH *cbs)
{
    int changed = 0;
    int i;
    if (!c || c->LockMaskHeld == 0) return;

    if ((c->LockMaskHeld & PDU_LOCK_COMP_PARAM) && g.LockedParamCLL == c->hCLL) {
        g.LockedParamCLL = 0;
        changed = 1;
    }
    if ((c->LockMaskHeld & PDU_LOCK_TX_QUEUE) && g.LockedTxCLL == c->hCLL) {
        g.LockedTxCLL = 0;
        changed = 1;
    }
    c->LockMaskHeld = 0;

    if (changed) {
        for (i = 0; i < MAX_CONNECTIONS; i++) {
            PDU_CONN_STATE *other = &g.Connections[i];
            if (other->InUse && other->hCLL != c->hCLL && other->ResourceId == c->ResourceId) {
                PushCllInfoEvent(other, PDU_INFO_RSC_LOCK_CHG, 0, cbs);
            }
        }
        if (g.hWorkerWakeEvent) SetEvent(g.hWorkerWakeEvent);
    }
}

static void DestroyCllSlot(PDU_CONN_STATE *c, CB_BATCH *cbs)
{
    if (!c || !c->InUse) return;

    /* 9.4.10.2(c): Cancel all CoPs without generating PDU_COPST_CANCELLED */
    CancelAllCoPs(c, 0, NULL);

    /* 9.4.10.2(e/f): Disconnect & auto-unlock shared resource */
    AutoUnlockResourceForCll(c, cbs);
    if (c->CllState != PDU_CLLST_OFFLINE) {
        c->CllState = PDU_CLLST_OFFLINE;
        if (c->BusTypeId == BUSTYPE_J1850_VPW) {
            ReleaseVpwPhysicalChannel();
        }
    }

    /* 9.4.10.2(b): Deep-free all unread items in EvtQ */
    evq_destroy(&c->EvtQ);

    CpBuffer_Free(&c->WorkingCP);
    CpBuffer_Free(&c->ActiveCP);

    if (c->pWorkingURID) {
        FreeURIDTableItem(c->pWorkingURID);
        c->pWorkingURID = NULL;
    }
    FreeVPWURIDTable(&c->ActiveURID);

    if (c->pActiveFilters) {
        if (c->pActiveFilters->pFilterData) free(c->pActiveFilters->pFilterData);
        free(c->pActiveFilters);
        c->pActiveFilters = NULL;
    }

    memset(c, 0, sizeof(PDU_CONN_STATE));
}

/* =========================================================================
 * Registry Helpers & DllMain
 * ========================================================================= */
#define REG_DPDUA_ROOT "SOFTWARE\\D-PDU API"
#define REG_VENDOR     "Bosch"
#define REG_MODULE     "MODULE_TYPE_ID_MDI_2"

static void WriteRegString(HKEY hKey, const char *name, const char *value)
{
    LOG1("Writing registry value %s = %s", name, value);
    RegSetValueExA(hKey, name, 0, REG_SZ, (const BYTE *)value, (DWORD)(strlen(value) + 1));
}

static int RegisterDll(void)
{
    char keyPath[256];
    char mdiPath[MAX_PATH];
    char *slash;
    HKEY hKey;
    LONG res;

    pdu_snprintf(keyPath, sizeof(keyPath), "%s\\%s\\%s", REG_DPDUA_ROOT, REG_VENDOR, REG_MODULE);
    res = RegCreateKeyExA(HKEY_LOCAL_MACHINE, keyPath, 0, NULL,
        REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL);
    if (res != ERROR_SUCCESS) {
        res = RegCreateKeyExA(HKEY_CURRENT_USER, keyPath, 0, NULL,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL);
        if (res != ERROR_SUCCESS) return 0;
    }

    strncpy(mdiPath, g.DllPath, MAX_PATH - 1);
    mdiPath[MAX_PATH - 1] = '\0';
    slash = strrchr(mdiPath, '\\');
    if (slash) strcpy(slash + 1, "MDI2.mdi");

    WriteRegString(hKey, "VCI_MODULE_DESCRIPTION_FILE", mdiPath);
    WriteRegString(hKey, "MVCI_LIBRARY_FILE", g.DllPath);
    WriteRegString(hKey, "SUPPLIER_NAME", "Bosch");
    WriteRegString(hKey, "SHORT_NAME", "D_PDU_API_Bosch_MDI_2");
    RegCloseKey(hKey);
    return 1;
}

static int UnregisterDll(void)
{
    char keyPath[256];
    pdu_snprintf(keyPath, sizeof(keyPath), "%s\\%s\\%s", REG_DPDUA_ROOT, REG_VENDOR, REG_MODULE);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, keyPath);
    RegDeleteKeyA(HKEY_CURRENT_USER, keyPath);
    return 1;
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID reserved)
{
    UNUSED(reserved);
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        if (!g_LogLockInit) {
            InitializeCriticalSection(&g_LogLock);
            g_LogLockInit = 1;
        }
        if (!g.GlobalLockInit) {
            InitializeCriticalSection(&g.GlobalLock);
            g.GlobalLockInit = 1;
        }
        Timestamp_Init();
        GetModuleFileNameA((HMODULE)hInst, g.DllPath, MAX_PATH);
        LOG1("DllMain PROCESS_ATTACH path=%s", g.DllPath);
        break;

    case DLL_PROCESS_DETACH:
        LOG0("DllMain PROCESS_DETACH");
        FlushAndCloseLogFile();
        if (g.GlobalLockInit) {
            DeleteCriticalSection(&g.GlobalLock);
            g.GlobalLockInit = 0;
        }
        if (g_LogLockInit) {
            DeleteCriticalSection(&g_LogLock);
            g_LogLockInit = 0;
        }
        break;
    }
    return TRUE;
}

HRESULT __stdcall DllRegisterServer(void)
{
    return RegisterDll() ? S_OK : E_FAIL;
}

HRESULT __stdcall DllUnregisterServer(void)
{
    return UnregisterDll() ? S_OK : E_FAIL;
}

/* =========================================================================
 * 9.4.2 PDUConstruct & 9.4.3 PDUDestruct
 * ========================================================================= */
PDU_API T_PDU_ERROR PDU_CALL PDUConstruct(CHAR8 *OptionStr, void *pAPITag)
{
    char *slash;
    FILE *f;
    int probe;

    LOG1("PDUConstruct: ENTER OptionStr=%s pAPITag=%p",
        OptionStr ? OptionStr : "(null)", pAPITag);

    EnterCriticalSection(&g.GlobalLock);

    /* 9.4.2.5 Table 10: Return SHARING_VIOLATION if already constructed without PDUDestruct */
    if (g.Constructed) {
        LOG0("PDUConstruct: Already constructed -> PDU_ERR_SHARING_VIOLATION");
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_SHARING_VIOLATION;
    }

    Timestamp_Init();
    g.pAPITag = pAPITag;
    if (OptionStr) {
        strncpy(g.OptionStr, OptionStr, sizeof(g.OptionStr) - 1);
        g.OptionStr[sizeof(g.OptionStr) - 1] = '\0';
    } else {
        g.OptionStr[0] = '\0';
    }

    strncpy(g.MdiPath, g.DllPath, MAX_PATH - 1);
    g.MdiPath[MAX_PATH - 1] = '\0';
    slash = strrchr(g.MdiPath, '\\');
    if (slash) {
        strcpy(slash + 1, "MDI2.mdi");
    } else {
        strcpy(g.MdiPath, "MDI2.mdi");
    }

    f = fopen(g.MdiPath, "r");
    if (!f) {
        LOG1("PDUConstruct: WARNING MDI2.mdi not found at %s (continuing with built-in MDF)", g.MdiPath);
    } else {
        fclose(f);
    }

    g.PhysBaudrate = BUSTYPE_J1850_VPW_BAUD;
    g.PhysIFRCtrl = 0;
    g.PhysLoopback = 0;
    g.PhysTransmitInd = 0;
    g.PhysStartMsgInd = 0;
    g.PhysTermination = 0;
    g.NextCoPHandle = 1;
    memset(g.FinishedRing, 0, sizeof(g.FinishedRing));
    g.FinishedRingIdx = 0;
    g.LastVpwTxDoneUs = 0;
    g.VpwChannelID = (unsigned long)-1;
    g.VpwPassAllFilterID = (unsigned long)-1;

    evq_init(&g.SystemEvtQ);
    evq_init(&g.ModuleEvtQ);

    probe = LoadAndProbeJ2534();
    if (probe == -2) {
        evq_destroy(&g.ModuleEvtQ);
        evq_destroy(&g.SystemEvtQ);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_SHARING_VIOLATION;
    }
    if (probe == -1) {
        evq_destroy(&g.ModuleEvtQ);
        evq_destroy(&g.SystemEvtQ);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_FCT_FAILED;
    }

    if (probe == 1) {
        g.NumModules = 1;
        g.ModuleHandle = 1;
        g.ModuleStatus = PDU_MODST_AVAIL;
    } else {
        /* 9.4.2.2(d): Succeed even if 0 MVCI modules detected */
        g.NumModules = 0;
        g.ModuleHandle = 1;
        g.ModuleStatus = PDU_MODST_NOT_AVAIL;
    }

    /* GM MDI 2 sentinel mutex required by Tech2Win / GDS2 */
    g.hIdentMutex = CreateMutexA(NULL, FALSE, "Global\\MDI-2.3.103.117");
    if (!g.hIdentMutex) {
        g.hIdentMutex = CreateMutexA(NULL, FALSE, "MDI-2.3.103.117");
    }

    g.Constructed = 1;
    StartWorkerThread();

    LOG1("PDUConstruct: EXIT OK numModules=%d hMod=%u status=0x%04X",
        g.NumModules, g.ModuleHandle, g.ModuleStatus);
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUDestruct(void)
{
    int i;
    char savedDllPath[MAX_PATH];

    LOG0("PDUDestruct: ENTER");
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }

    g.SystemCallback = NULL;
    g.ModuleCallback = NULL;

    StopWorkerThread();
    StopRxThreadGlobal();

    for (i = 0; i < MAX_CONNECTIONS; i++) {
        if (g.Connections[i].InUse) {
            DestroyCllSlot(&g.Connections[i], NULL);
        }
    }

    if (g.VpwChannelOpen) {
        if (g.VpwPassAllFilterID != (unsigned long)-1 && g.pfStopFilter) {
            g.pfStopFilter(g.VpwChannelID, g.VpwPassAllFilterID);
        }
        if (g.pfDisconnect) g.pfDisconnect(g.VpwChannelID);
        g.VpwChannelOpen = 0;
        g.VpwChannelID = (unsigned long)-1;
    }

    if (g.DeviceOpen && g.pfClose) {
        g.pfClose(g.J2534DeviceID);
        g.DeviceOpen = 0;
    }

    if (g.hJ2534Dll) {
        FreeLibrary(g.hJ2534Dll);
        g.hJ2534Dll = NULL;
    }

    if (g.hIdentMutex) {
        CloseHandle(g.hIdentMutex);
        g.hIdentMutex = NULL;
    }

    evq_destroy(&g.ModuleEvtQ);
    evq_destroy(&g.SystemEvtQ);

    strncpy(savedDllPath, g.DllPath, MAX_PATH - 1);
    savedDllPath[MAX_PATH - 1] = '\0';

    g.Constructed = 0;
    g.pAPITag = NULL;
    g.NumModules = 0;
    g.ModuleStatus = PDU_MODST_NOT_AVAIL;
    g.LockedParamCLL = 0;
    g.LockedTxCLL = 0;
    strncpy(g.DllPath, savedDllPath, MAX_PATH - 1);
    g.DllPath[MAX_PATH - 1] = '\0';

    LeaveCriticalSection(&g.GlobalLock);
    LOG0("PDUDestruct: EXIT OK");
    FlushLogFileNow();
    return PDU_STATUS_NOERROR;
}

/* =========================================================================
 * 9.4.24 PDUGetModuleIds, 9.4.29 PDUModuleConnect, 9.4.30 PDUModuleDisconnect
 * ========================================================================= */
PDU_API T_PDU_ERROR PDU_CALL PDUGetModuleIds(PDU_MODULE_ITEM **pModuleIdList)
{
    PDU_MODULE_ITEM *item;

    LOG1("PDUGetModuleIds: ENTER pModuleIdList=%p", pModuleIdList);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pModuleIdList) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }

    item = (PDU_MODULE_ITEM *)calloc(1, sizeof(PDU_MODULE_ITEM));
    if (!item) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_FCT_FAILED;
    }
    item->ItemType = PDU_IT_MODULE_ID;
    item->NumEntries = (UNUM32)g.NumModules;

    if (g.NumModules > 0) {
        PDU_MODULE_DATA *mods = (PDU_MODULE_DATA *)calloc(g.NumModules, sizeof(PDU_MODULE_DATA));
        if (!mods) {
            free(item);
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_FCT_FAILED;
        }
        mods[0].ModuleTypeId = MDI2_MODULE_TYPE_ID;
        mods[0].hMod = g.ModuleHandle;
        mods[0].ModuleStatus = g.ModuleStatus;
        mods[0].pVendorModuleName = pdu_strdup("22124708");
        mods[0].pVendorAdditionalInfo = pdu_strdup("IFType='USB' IPAddress='192.168.171.2'");
        item->pModuleData = mods;

        logmsg("PDUGetModuleIds: mod[0] hMod=%u TypeId=%u Status=0x%04X",
            mods[0].hMod, mods[0].ModuleTypeId, mods[0].ModuleStatus);
    }

    *pModuleIdList = item;
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUModuleConnect(UNUM32 hMod)
{
    LOG1("PDUModuleConnect: ENTER hMod=0x%08X", hMod);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (g.NumModules == 0 || (hMod != g.ModuleHandle && hMod != PDU_HANDLE_UNDEF)) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus == PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;
    }
    if (g.ModuleStatus != PDU_MODST_AVAIL) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_FCT_FAILED;
    }

    if (!g.DeviceOpen && g.pfOpen) {
        long r = g.pfOpen(NULL, &g.J2534DeviceID);
        if (r != J2534_STATUS_NOERROR) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_COMM_PC_TO_VCI_FAILED;
        }
        g.DeviceOpen = 1;
    }

    g.ModuleStatus = PDU_MODST_READY;
    LOG0("PDUModuleConnect: ModuleStatus -> PDU_MODST_READY");
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUModuleDisconnect(UNUM32 hMod)
{
    int i;
    LOG1("PDUModuleDisconnect: ENTER hMod=0x%08X", hMod);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (g.NumModules == 0 || (hMod != g.ModuleHandle && hMod != PDU_HANDLE_UNDEF)) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    for (i = 0; i < MAX_CONNECTIONS; i++) {
        if (g.Connections[i].InUse) {
            DestroyCllSlot(&g.Connections[i], NULL);
        }
    }
    evq_clear(&g.ModuleEvtQ);
    g.ModuleCallback = NULL;

    /* Table 3 Action 8: if lost comm occurred, increment module handle if re-detected */
    if (g.ModLastError == PDU_ERR_EVT_LOST_COMM_TO_VCI) {
        g.ModuleHandle++;
        g.ModLastError = PDU_ERR_EVT_NOERROR;
    }
    g.ModuleStatus = PDU_MODST_AVAIL;

    LOG0("PDUModuleDisconnect: ModuleStatus -> PDU_MODST_AVAIL");
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

/* =========================================================================
 * 9.4.5 PDUGetVersion, 9.4.31 PDUGetTimestamp, 9.4.6 PDUGetStatus, 9.4.7 PDUGetLastError
 * ========================================================================= */
PDU_API T_PDU_ERROR PDU_CALL PDUGetVersion(UNUM32 hMod, PDU_VERSION_DATA *pVersionData)
{
    LOG1("PDUGetVersion: ENTER hMod=%u pVer=%p", hMod, pVersionData);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pVersionData) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    memset(pVersionData, 0, sizeof(PDU_VERSION_DATA));
    pVersionData->MVCI_Part1StandardVersion = 33620224UL;
    pVersionData->MVCI_Part2StandardVersion = 33685504UL;
    pVersionData->HwSerialNumber = 22124708UL;
    strncpy(pVersionData->HwName, "MDI", sizeof(pVersionData->HwName) - 1);
    pVersionData->HwVersion = 65536UL; /* 0x00010000 - exact GM MDI validation value */
    pVersionData->HwDate = 637603840UL;
    pVersionData->HwInterface = 1UL;
    strncpy(pVersionData->FwName, "MDI", sizeof(pVersionData->FwName) - 1);
    pVersionData->FwVersion = 134440821UL;
    pVersionData->FwDate = 788925952UL;
    strncpy(pVersionData->VendorName, "Bosch", sizeof(pVersionData->VendorName) - 1);
    strncpy(pVersionData->PDUApiSwName, "MDI PDU-API", sizeof(pVersionData->PDUApiSwName) - 1);
    pVersionData->PDUApiSwVersion = 134440821UL;
    pVersionData->PDUApiSwDate = 788925952UL;

    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUGetTimestamp(UNUM32 hMod, UNUM32 *pTimestamp)
{
    EnterCriticalSection(&g.GlobalLock);
    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pTimestamp) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    *pTimestamp = GetTimestampUs();
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUGetStatus(
    UNUM32        hMod,
    UNUM32        hCLL,
    UNUM32        hCoP,
    T_PDU_STATUS *pStatusCode,
    UNUM32       *pTimestamp,
    UNUM32       *pExtraInfo)
{
    PDU_CONN_STATE *c;
    int i;

    LOG1("PDUGetStatus: hMod=0x%08X hCLL=0x%08X hCoP=0x%08X", hMod, hCLL, hCoP);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pStatusCode || !pTimestamp || !pExtraInfo) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }

    *pTimestamp = GetTimestampUs();
    *pExtraInfo = 0;

    /* 9.4.6.4: Module status (allowed before PDUModuleConnect per Table 14) */
    if (hCLL == PDU_HANDLE_UNDEF) {
        if (hCoP != PDU_HANDLE_UNDEF) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        *pStatusCode = g.ModuleStatus;
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;
    }

    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }

    /* CLL status */
    if (hCoP == PDU_HANDLE_UNDEF) {
        *pStatusCode = c->CllState;
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;
    }

    /* CoP status */
    for (i = 0; i < MAX_COPS_PER_CLL; i++) {
        if (c->CoPs[i].InUse && c->CoPs[i].hCoP == hCoP) {
            *pStatusCode = c->CoPs[i].State;
            LOG1("PDUGetStatus: active CoP %u -> 0x%04X", hCoP, *pStatusCode);
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_STATUS_NOERROR;
        }
    }
    if (LookupFinishedCoP(c, hCoP, pStatusCode)) {
        LOG1("PDUGetStatus: finished CoP %u -> 0x%04X", hCoP, *pStatusCode);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;
    }

    LOG1("PDUGetStatus: unknown CoP %u -> PDU_ERR_INVALID_HANDLE", hCoP);
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_ERR_INVALID_HANDLE;
}

PDU_API T_PDU_ERROR PDU_CALL PDUGetLastError(
    UNUM32         hMod,
    UNUM32         hCLL,
    T_PDU_ERR_EVT *pErrorCode,
    UNUM32        *phCoP,
    UNUM32        *pTimestamp,
    UNUM32        *pExtraErrorInfo)
{
    PDU_CONN_STATE *c;

    LOG1("PDUGetLastError: hMod=0x%08X hCLL=0x%08X", hMod, hCLL);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pErrorCode || !phCoP || !pTimestamp || !pExtraErrorInfo) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    if (hCLL == PDU_HANDLE_UNDEF) {
        *pErrorCode = g.ModLastError;
        *phCoP = PDU_HANDLE_UNDEF;
        *pTimestamp = g.ModLastErrorTimestamp;
        *pExtraErrorInfo = g.ModLastErrorExtra;
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;
    }

    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }

    *pErrorCode = c->LastErrorCode;
    *phCoP = c->LastErrorCoP;
    *pTimestamp = c->LastErrorTimestamp;
    *pExtraErrorInfo = c->LastErrorExtra;

    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

/* =========================================================================
 * 9.4.23 PDUGetObjectId & PDUGetObjectIds (Strict MDI2.mdi VPW Catalog)
 * ========================================================================= */
static UNUM32 LookupMdfObjectId(UNUM32 pduObjectType, const CHAR8 *pShortname)
{
    size_t i;
    if (!pShortname) return PDU_ID_UNDEF;

    switch (pduObjectType) {
    case PDU_OBJT_BUSTYPE: {
        static const struct { const char *name; UNUM32 id; } kBusTypes[] = {
            { "SAE_J1850_VPW",       BUSTYPE_J1850_VPW },
            { "ISO_11898_2_DWCAN",   0x1001UL },
            { "ISO_11898_3_DWFTCAN", 0x1002UL },
            { "ISO_9141_2_UART",     0x1003UL },
            { "ISO_14230_1_UART",    0x1004UL },
            { "SAE_J1939_11_DWCAN",  0x1005UL },
            { "SAE_J2411_SWCAN",     0x1006UL },
            { "SAE_J2740_UART",      0x1007UL },
            { "KW_UART",             0x1008UL },
            { "SAE_J1850_PWM",       0x1009UL }
        };
        for (i = 0; i < sizeof(kBusTypes) / sizeof(kBusTypes[0]); i++) {
            if (strcmp(pShortname, kBusTypes[i].name) == 0) {
                return kBusTypes[i].id;
            }
        }
        return PDU_ID_UNDEF;
    }

    case PDU_OBJT_PROTOCOL: {
        static const struct { const char *name; UNUM32 id; } kProtocols[] = {
            { "SAE_J2190_on_SAE_J1850_VPW",   PROTO_ID_J2190_J1850VPW },
            { "ISO_15031_5_on_SAE_J1850_VPW", PROTO_ID_ISO15031_J1850VPW },
            { "ISO_OBD_on_SAE_J1850",         PROTO_ID_ISOOB_J1850 },
            { "SAE_J2190_on_ISO_9141_2",      0x2001UL },
            { "ISO_15031_5_on_ISO_15765_4",   0x2002UL },
            { "ISO_14230_3_on_ISO_14230_2",   0x2003UL },
            { "ISO_15765_3_on_ISO_15765_2",   0x2004UL },
            { "SAE_J1939_73_on_SAE_J1939_21", 0x2005UL },
            { "ISO_11898_RAW",                0x2006UL },
            { "XDE_5024_on_XDE_5024_UART",    0x2007UL },
            { "KW82_on_KW_UART",              0x2008UL },
            { "KW81_on_KW_UART",              0x2009UL },
            { "KW309_on_KW_UART",             0x200AUL },
            { "SAE_J2190_on_SAE_J1850_PWM",   0x200BUL },
            { "ISO_15031_5_on_SAE_J1850_PWM", 0x200CUL }
        };
        for (i = 0; i < sizeof(kProtocols) / sizeof(kProtocols[0]); i++) {
            if (strcmp(pShortname, kProtocols[i].name) == 0) {
                return kProtocols[i].id;
            }
        }
        return PDU_ID_UNDEF;
    }

    case PDU_OBJT_RESOURCE:
        for (i = 0; i < NUM_RESOURCES; i++) {
            if (strcmp(pShortname, g_Resources[i].ShortName) == 0) {
                return g_Resources[i].ResourceId;
            }
        }
        return PDU_ID_UNDEF;

    case PDU_OBJT_PINTYPE:
        if (strcmp(pShortname, "HI") == 0) return 1UL;
        if (strcmp(pShortname, "LOW") == 0) return 2UL;
        if (strcmp(pShortname, "K") == 0) return 3UL;
        if (strcmp(pShortname, "L") == 0) return 4UL;
        if (strcmp(pShortname, "TX") == 0) return 5UL;
        if (strcmp(pShortname, "RX") == 0) return 6UL;
        if (strcmp(pShortname, "PLUS") == 0) return PINTYPE_PLUS;
        if (strcmp(pShortname, "MINUS") == 0) return 8UL;
        if (strcmp(pShortname, "SINGLE") == 0) return 9UL;
        return PDU_ID_UNDEF;

    case PDU_OBJT_IO_CTRL: {
        static const struct { const char *name; UNUM32 id; } kIoCtls[] = {
            { "PDU_IOCTL_RESET",                       PDU_IOCTL_RESET },
            { "PDU_IOCTL_CLEAR_TX_QUEUE",              PDU_IOCTL_CLEAR_TX_QUEUE },
            { "PDU_IOCTL_SUSPEND_TX_QUEUE",            PDU_IOCTL_SUSPEND_TX_QUEUE },
            { "PDU_IOCTL_RESUME_TX_QUEUE",             PDU_IOCTL_RESUME_TX_QUEUE },
            { "PDU_IOCTL_CLEAR_RX_QUEUE",              PDU_IOCTL_CLEAR_RX_QUEUE },
            { "PDU_IOCTL_READ_VBATT",                  PDU_IOCTL_READ_VBATT },
            { "PDU_IOCTL_SET_PROG_VOLTAGE",            PDU_IOCTL_SET_PROG_VOLTAGE },
            { "PDU_IOCTL_READ_PROG_VOLTAGE",           PDU_IOCTL_READ_PROG_VOLTAGE },
            { "PDU_IOCTL_GENERIC",                     PDU_IOCTL_GENERIC },
            { "PDU_IOCTL_SET_BUFFER_SIZE",             PDU_IOCTL_SET_BUFFER_SIZE },
            { "PDU_IOCTL_GET_CABLE_ID",                PDU_IOCTL_GET_CABLE_ID },
            { "PDU_IOCTL_START_MSG_FILTER",            PDU_IOCTL_START_MSG_FILTER },
            { "PDU_IOCTL_STOP_MSG_FILTER",             PDU_IOCTL_STOP_MSG_FILTER },
            { "PDU_IOCTL_CLEAR_MSG_FILTER",            PDU_IOCTL_CLEAR_MSG_FILTER },
            { "PDU_IOCTL_SET_EVENT_QUEUE_PROPERTIES",  PDU_IOCTL_SET_EVENT_QUEUE_PROPS },
            { "PDU_IOCTL_SET_EVENT_QUEUE_PROPS",       PDU_IOCTL_SET_EVENT_QUEUE_PROPS },
            { "PDU_IOCTL_SEND_BREAK",                  PDU_IOCTL_SEND_BREAK },
            { "PDU_IOCTL_READ_IGNITION_SENSE_STATE",   PDU_IOCTL_READ_IGNITION_SENSE },
            { "PDU_IOCTL_READ_IGNITION_SENSE",         PDU_IOCTL_READ_IGNITION_SENSE },
            { "PDU_IOCTL_CLEAR_TX_PENDING",            PDU_IOCTL_CLEAR_TX_PENDING }
        };
        for (i = 0; i < sizeof(kIoCtls) / sizeof(kIoCtls[0]); i++) {
            if (strcmp(pShortname, kIoCtls[i].name) == 0) {
                return kIoCtls[i].id;
            }
        }
        return PDU_ID_UNDEF;
    }

    case PDU_OBJT_COMPARAM:
        for (i = 0; i < NUM_COMPARAM_DEFS; i++) {
            if (strcmp(pShortname, g_ComParamDefs[i].ShortName) == 0 ||
                (g_ComParamDefs[i].AltShortName && strcmp(pShortname, g_ComParamDefs[i].AltShortName) == 0)) {
                return g_ComParamDefs[i].ComParamId;
            }
        }
        /* Fallback for any unlisted GM-proprietary CP_* ComParam queried during MDI2 verification */
        if (strncmp(pShortname, "CP_", 3) == 0) {
            return 0x3FFFUL;
        }
        return PDU_ID_UNDEF;

    default:
        return PDU_ID_UNDEF;
    }
}

PDU_API T_PDU_ERROR PDU_CALL PDUGetObjectId(
    UNUM32  pduObjectType,
    CHAR8  *pShortname,
    UNUM32 *pPduObjectId)
{
    EnterCriticalSection(&g.GlobalLock);
    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pShortname || !pPduObjectId) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (pduObjectType < PDU_OBJT_PROTOCOL || pduObjectType > PDU_OBJT_RESOURCE) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }

    *pPduObjectId = LookupMdfObjectId(pduObjectType, pShortname);
    LOG1("PDUGetObjectId: type=0x%04X name=%s -> id=0x%08X", pduObjectType, pShortname, *pPduObjectId);
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUGetObjectIds(
    UNUM32       pduObjectType,
    UNUM32       NumItems,
    const CHAR8 **ppShortNames,
    UNUM32      **ppIds)
{
    UNUM32 i;
    LOG1("PDUGetObjectIds: type=0x%04X NumItems=%u", pduObjectType, NumItems);
    EnterCriticalSection(&g.GlobalLock);
    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (NumItems > 0 && (!ppShortNames || !ppIds)) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    for (i = 0; i < NumItems; i++) {
        if (ppShortNames[i] && ppIds[i]) {
            *(ppIds[i]) = LookupMdfObjectId(pduObjectType, ppShortNames[i]);
            if (*(ppIds[i]) == PDU_ID_UNDEF) {
                LOG1("PDUGetObjectIds: UNRESOLVED type=0x%04X name=%s", pduObjectType, ppShortNames[i]);
            }
        }
    }
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

/* =========================================================================
 * 9.4.25 PDUGetResourceIds, 9.4.8 PDUGetResourceStatus, 9.4.26 PDUGetConflictingResources
 * ========================================================================= */
static int MatchRscData(const MDF_RESOURCE_DEF *r, const PDU_RSC_DATA *q)
{
    UNUM32 p;
    if (!r || !q) return 0;
    if (q->BusTypeId != PDU_ID_UNDEF && q->BusTypeId != 0 && q->BusTypeId != r->BusTypeId) {
        return 0;
    }
    if (q->ProtocolId != PDU_ID_UNDEF && q->ProtocolId != 0 && q->ProtocolId != r->ProtocolId) {
        return 0;
    }
    if (q->NumPinData > 0 && q->pDLCPinData) {
        /* Resource 395/1005/1027 only routes DLC Pin 2 (PLUS = 7) */
        if (q->NumPinData > 1) return 0;
        for (p = 0; p < q->NumPinData; p++) {
            if (q->pDLCPinData[p].DLCPinNumber != r->DLCPinNumber) return 0;
            if (q->pDLCPinData[p].DLCPinTypeId != PDU_ID_UNDEF &&
                q->pDLCPinData[p].DLCPinTypeId != 0 &&
                q->pDLCPinData[p].DLCPinTypeId != r->DLCPinTypeId) {
                return 0;
            }
        }
    }
    return 1;
}

PDU_API T_PDU_ERROR PDU_CALL PDUGetResourceIds(
    UNUM32           hMod,
    PDU_RSC_DATA    *pResourceIdData,
    PDU_RSC_ID_ITEM **pResourceIdList)
{
    UNUM32 matchedIds[NUM_RESOURCES];
    UNUM32 matchCount = 0;
    PDU_RSC_ID_ITEM *item;
    size_t i;

    LOG1("PDUGetResourceIds: hMod=0x%08X pRscData=%p ppList=%p", hMod, pResourceIdData, pResourceIdList);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pResourceIdData || !pResourceIdList) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (hMod != PDU_HANDLE_UNDEF && (g.NumModules == 0 || hMod != g.ModuleHandle)) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }

    if (g.NumModules > 0) {
        for (i = 0; i < NUM_RESOURCES; i++) {
            if (MatchRscData(&g_Resources[i], pResourceIdData)) {
                matchedIds[matchCount++] = g_Resources[i].ResourceId;
            }
        }
    }

    item = (PDU_RSC_ID_ITEM *)calloc(1, sizeof(PDU_RSC_ID_ITEM));
    if (!item) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_FCT_FAILED;
    }
    item->ItemType = PDU_IT_RSC_ID;

    if (matchCount > 0) {
        PDU_RSC_ID_ITEM_DATA *entry = (PDU_RSC_ID_ITEM_DATA *)calloc(1, sizeof(PDU_RSC_ID_ITEM_DATA));
        UNUM32 *idArr = (UNUM32 *)calloc(matchCount, sizeof(UNUM32));
        if (!entry || !idArr) {
            if (entry) free(entry);
            if (idArr) free(idArr);
            free(item);
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_FCT_FAILED;
        }
        memcpy(idArr, matchedIds, matchCount * sizeof(UNUM32));
        entry->hMod = g.ModuleHandle;
        entry->NumIds = matchCount;
        entry->pResourceIdArray = idArr;
        item->NumModules = 1;
        item->pResourceIdDataArray = entry;
    } else {
        item->NumModules = 0;
        item->pResourceIdDataArray = NULL;
    }

    *pResourceIdList = item;
    LOG1("PDUGetResourceIds: matched %u VPW resources", matchCount);
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUGetResourceStatus(PDU_RSC_STATUS_ITEM *pResourceStatus)
{
    UNUM32 i;
    int cIdx;

    LOG1("PDUGetResourceStatus: NumEntries=%u", pResourceStatus ? pResourceStatus->NumEntries : 0);
    EnterCriticalSection(&g.GlobalLock);
    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pResourceStatus ||
        (pResourceStatus->NumEntries > 0 && !pResourceStatus->pResourceStatusData)) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }

    for (i = 0; i < pResourceStatus->NumEntries; i++) {
        PDU_RSC_STATUS_DATA *d = &pResourceStatus->pResourceStatusData[i];
        int validRsc = 0;
        int inUse = 0;
        size_t r;

        if (g.NumModules == 0 || d->hMod != g.ModuleHandle) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        if (g.ModuleStatus != PDU_MODST_READY) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_MODULE_NOT_CONNECTED;
        }

        for (r = 0; r < NUM_RESOURCES; r++) {
            if (g_Resources[r].ResourceId == d->ResourceId) {
                validRsc = 1;
                break;
            }
        }
        if (!validRsc) {
            d->ResourceStatus = PDU_RSCST_NOT_AVAIL;
            continue;
        }

        for (cIdx = 0; cIdx < MAX_CONNECTIONS; cIdx++) {
            if (g.Connections[cIdx].InUse) {
                inUse = 1;
                break;
            }
        }
        d->ResourceStatus = inUse ? PDU_RSCST_AVAIL_IN_USE : PDU_RSCST_AVAIL_NOT_IN_USE;
        if (g.LockedParamCLL != 0) d->ResourceStatus |= PDU_RSCST_LOCKED_PARAM;
        if (g.LockedTxCLL != 0) d->ResourceStatus |= PDU_RSCST_LOCKED_TX;
    }

    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUGetConflictingResources(
    UNUM32                  resourceId,
    PDU_MODULE_ITEM        *pInputModuleList,
    PDU_RSC_CONFLICT_ITEM **pOutputConflictList)
{
    PDU_RSC_CONFLICT_ITEM *out;
    UNUSED(pInputModuleList);
    LOG1("PDUGetConflictingResources: resourceId=%u", resourceId);
    EnterCriticalSection(&g.GlobalLock);
    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pOutputConflictList) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }

    out = (PDU_RSC_CONFLICT_ITEM *)calloc(1, sizeof(PDU_RSC_CONFLICT_ITEM));
    if (!out) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_FCT_FAILED;
    }
    out->ItemType = PDU_IT_RSC_CONFLICT;
    out->NumEntries = 0;
    out->pRscConflictData = NULL;

    *pOutputConflictList = out;
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

/* =========================================================================
 * 9.4.9 PDUCreateComLogicalLink, 9.4.10 PDUDestroyComLogicalLink,
 * 9.4.11 PDUConnect, 9.4.12 PDUDisconnect, 9.4.13/14 Lock/Unlock
 * ========================================================================= */
PDU_API T_PDU_ERROR PDU_CALL PDUCreateComLogicalLink(
    UNUM32         hMod,
    PDU_RSC_DATA  *pRscData,
    UNUM32         resourceId,
    void          *pCllTag,
    UNUM32        *phCLL,
    PDU_FLAG_DATA *pCllCreateFlag)
{
    const MDF_RESOURCE_DEF *matchedRsc = NULL;
    PDU_CONN_STATE *c = NULL;
    size_t r;
    int slot = -1;
    int i;

    LOG1("PDUCreateComLogicalLink: hMod=0x%08X rscId=0x%08X pRscData=%p pTag=%p",
        hMod, resourceId, pRscData, pCllTag);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!phCLL) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    /* 9.4.9.4: Specific resource vs Unknown resource lookup */
    if (resourceId != PDU_ID_UNDEF) {
        for (r = 0; r < NUM_RESOURCES; r++) {
            if (g_Resources[r].ResourceId == resourceId) {
                matchedRsc = &g_Resources[r];
                break;
            }
        }
    } else if (pRscData) {
        for (r = 0; r < NUM_RESOURCES; r++) {
            if (MatchRscData(&g_Resources[r], pRscData)) {
                matchedRsc = &g_Resources[r];
                break;
            }
        }
    } else {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }

    if (!matchedRsc) {
        /*
         * Tech2Win pre-creates auxiliary OFFLINE ComLogicalLinks (HS-CAN / SW-CAN / UART)
         * and configures ComParams on them without physical transceivers on a Class 2 vehicle.
         * Allocate an isolated auxiliary CLL slot so link creation succeeds cleanly while
         * PDUConnect fast-aborts (PDU_ERR_FCT_FAILED) back to Class 2 VPW!
         */
        int isKnownAuxGm = 0;
        if (pRscData) {
            if ((pRscData->BusTypeId >= 0x1001UL && pRscData->BusTypeId <= 0x1009UL) ||
                (pRscData->ProtocolId >= 0x2001UL && pRscData->ProtocolId <= 0x200CUL)) {
                isKnownAuxGm = 1;
            }
        }
        if (isKnownAuxGm) {
            LOG1("PDUCreateComLogicalLink: Accepting auxiliary GM bus=0x%08X proto=0x%08X pins=%u in isolated slot",
                pRscData->BusTypeId, pRscData->ProtocolId, pRscData->NumPinData);
        } else {
            LOG1("PDUCreateComLogicalLink: Rejected unsupported resource (rscId=0x%08X bus=0x%08X proto=0x%08X pins=%u)",
                resourceId,
                pRscData ? pRscData->BusTypeId : 0,
                pRscData ? pRscData->ProtocolId : 0,
                pRscData ? pRscData->NumPinData : 0);
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_MUX_RSC_NOT_SUPPORTED;
        }
    }

    /* Allocate a fresh 1-based CLL slot (NEVER alias an existing CLL!) */
    for (i = 0; i < MAX_CONNECTIONS; i++) {
        if (!g.Connections[i].InUse) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_RESOURCE_BUSY;
    }

    c = &g.Connections[slot];
    memset(c, 0, sizeof(PDU_CONN_STATE));
    c->InUse = 1;
    c->hCLL = (UNUM32)(slot + 1);
    c->hMod = hMod;
    c->ResourceId = matchedRsc ? matchedRsc->ResourceId : (0xF000UL + (UNUM32)(slot + 1));
    c->ProtocolId = matchedRsc ? matchedRsc->ProtocolId : (pRscData ? pRscData->ProtocolId : 0);
    c->BusTypeId = matchedRsc ? matchedRsc->BusTypeId : (pRscData ? pRscData->BusTypeId : 0);
    c->pCllTag = pCllTag;
    c->CllState = PDU_CLLST_OFFLINE;
    c->LastErrorCode = PDU_ERR_EVT_NOERROR;
    c->LastErrorCoP = PDU_HANDLE_UNDEF;

    /* Table D.6 CllCreateFlag + Bosch/GM MDI byte 1 extension (Ghidra FUN_10014c50 line 17042) */
    if (pCllCreateFlag && pCllCreateFlag->NumFlagBytes >= 1 && pCllCreateFlag->pFlagData) {
        c->RawMode = (pCllCreateFlag->pFlagData[0] & 0x80) != 0;
        c->ChecksumMode = (pCllCreateFlag->pFlagData[0] & 0x40) != 0;
        if (pCllCreateFlag->NumFlagBytes >= 2 && pCllCreateFlag->pFlagData[1] != 0) {
            c->SuppressExecuting = 1;
        }
    }

    evq_init(&c->EvtQ);
    CpBuffer_InitDefaults(&c->WorkingCP, c->ProtocolId);
    CpBuffer_InitDefaults(&c->ActiveCP, c->ProtocolId);

    c->pWorkingURID = CreateDefaultURIDTemplate();
    c->URIDSetByApp = 0;
    Cll_SyncURID(c);

    /* 9.4.13.3(a): If another CLL holds a TX queue lock, new CLL starts suspended */
    if (g.LockedTxCLL != 0 && g.LockedTxCLL != c->hCLL) {
        c->TxQueueSuspended = 1;
    }

    *phCLL = c->hCLL;
    LOG1("PDUCreateComLogicalLink: EXIT OK hCLL=%u rsc=%u proto=%u RawMode=%d Checksum=%d SuppressExec=%d",
        c->hCLL, c->ResourceId, c->ProtocolId, c->RawMode, c->ChecksumMode, c->SuppressExecuting);
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUDestroyComLogicalLink(UNUM32 hMod, UNUM32 hCLL)
{
    CB_BATCH cbs;
    PDU_CONN_STATE *c;

    LOG1("PDUDestroyComLogicalLink: hMod=0x%08X hCLL=%u", hMod, hCLL);
    cb_batch_init(&cbs);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }

    DestroyCllSlot(c, &cbs);
    LeaveCriticalSection(&g.GlobalLock);

    cb_batch_fire(&cbs);
    LOG1("PDUDestroyComLogicalLink: EXIT OK hCLL=%u", hCLL);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUConnect(UNUM32 hMod, UNUM32 hCLL)
{
    CB_BATCH cbs;
    PDU_CONN_STATE *c;
    T_PDU_ERROR err;

    LOG1("PDUConnect: ENTER hMod=0x%08X hCLL=%u", hMod, hCLL);
    cb_batch_init(&cbs);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (c->CllState != PDU_CLLST_OFFLINE) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_CLL_CONNECTED;
    }

    /* Non-VPW auxiliary links (e.g. GMLAN CAN scan on Class 2 vehicle): fail fast so Tech2Win switches to Class 2 VPW! */
    if (c->BusTypeId != BUSTYPE_J1850_VPW) {
        LOG1("PDUConnect: Rejecting non-VPW auxiliary bus=0x%08X on hCLL=%u -> PDU_ERR_FCT_FAILED", c->BusTypeId, hCLL);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_FCT_FAILED;
    }

    /* 9.4.11.2(b/c): Move Working ComParams & Working URID into Active buffers */
    PromoteWorkingComParams(c, &cbs);
    Cll_SyncURID(c);

    /* 9.4.11.2(d/e): Physically connect to J1850 VPW bus and install filter */
    if (c->BusTypeId == BUSTYPE_J1850_VPW) {
        err = AcquireVpwPhysicalChannel();
        if (err != PDU_STATUS_NOERROR) {
            LeaveCriticalSection(&g.GlobalLock);
            cb_batch_fire(&cbs);
            return err;
        }
    }

    /* 9.4.11.2(f): Transition to PDU_CLLST_ONLINE and push status event + fire callback */
    c->CllState = PDU_CLLST_ONLINE;
    PushCllStatusEvent(c, PDU_HANDLE_UNDEF, NULL, PDU_CLLST_ONLINE, &cbs);

    LeaveCriticalSection(&g.GlobalLock);
    cb_batch_fire(&cbs);
    LOG1("PDUConnect: EXIT OK hCLL=%u -> ONLINE", hCLL);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUDisconnect(UNUM32 hMod, UNUM32 hCLL)
{
    CB_BATCH cbs;
    PDU_CONN_STATE *c;

    LOG1("PDUDisconnect: ENTER hMod=0x%08X hCLL=%u", hMod, hCLL);
    cb_batch_init(&cbs);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (c->CllState == PDU_CLLST_OFFLINE) {
        if (c->BusTypeId != BUSTYPE_J1850_VPW) {
            /* Emit 0x8050 OFFLINE event for aborted auxiliary non-VPW link so Tech2Win teardown never waits 10s */
            PushCllStatusEvent(c, PDU_HANDLE_UNDEF, NULL, PDU_CLLST_OFFLINE, &cbs);
            LeaveCriticalSection(&g.GlobalLock);
            cb_batch_fire(&cbs);
            LOG1("PDUDisconnect: Aux non-VPW hCLL=%u fast OFFLINE ack", hCLL);
            return PDU_STATUS_NOERROR;
        }
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_CLL_NOT_CONNECTED;
    }

    /* 9.4.12.2(b/c/d/e): Cancel CoPs, preserve ComParams & filters, auto-unlock, disconnect physical */
    CancelAllCoPs(c, 1, &cbs);
    AutoUnlockResourceForCll(c, &cbs);
    c->CllState = PDU_CLLST_OFFLINE;
    c->TxCount = 0;
    c->LastTxHdr = 0;
    c->LastTxDst = 0;
    c->LastTxSid = 0;
    c->LastTxUs = 0;
    if (c->BusTypeId == BUSTYPE_J1850_VPW) {
        ReleaseVpwPhysicalChannel();
    }

    PushCllStatusEvent(c, PDU_HANDLE_UNDEF, NULL, PDU_CLLST_OFFLINE, &cbs);

    LeaveCriticalSection(&g.GlobalLock);
    cb_batch_fire(&cbs);
    LOG1("PDUDisconnect: EXIT OK hCLL=%u -> OFFLINE", hCLL);
    FlushLogFileNow();
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDULockResource(UNUM32 hMod, UNUM32 hCLL, UNUM32 LockMask)
{
    CB_BATCH cbs;
    PDU_CONN_STATE *c;
    int i;

    LOG1("PDULockResource: hMod=%u hCLL=%u mask=0x%08X", hMod, hCLL, LockMask);
    cb_batch_init(&cbs);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }
    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if ((LockMask & ~PDU_LOCK_MASK_VALID) != 0 || LockMask == 0) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (((LockMask & PDU_LOCK_COMP_PARAM) && g.LockedParamCLL != 0 && g.LockedParamCLL != hCLL) ||
        ((LockMask & PDU_LOCK_TX_QUEUE) && g.LockedTxCLL != 0 && g.LockedTxCLL != hCLL)) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_RSC_LOCKED;
    }

    if (LockMask & PDU_LOCK_COMP_PARAM) g.LockedParamCLL = hCLL;
    if (LockMask & PDU_LOCK_TX_QUEUE) g.LockedTxCLL = hCLL;
    c->LockMaskHeld |= LockMask;

    for (i = 0; i < MAX_CONNECTIONS; i++) {
        PDU_CONN_STATE *other = &g.Connections[i];
        if (other->InUse && other->hCLL != hCLL) {
            PushCllInfoEvent(other, PDU_INFO_RSC_LOCK_CHG, LockMask, &cbs);
        }
    }

    LeaveCriticalSection(&g.GlobalLock);
    cb_batch_fire(&cbs);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUUnlockResource(UNUM32 hMod, UNUM32 hCLL, UNUM32 LockMask)
{
    CB_BATCH cbs;
    PDU_CONN_STATE *c;
    int i;

    LOG1("PDUUnlockResource: hMod=%u hCLL=%u mask=0x%08X", hMod, hCLL, LockMask);
    cb_batch_init(&cbs);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }
    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if ((LockMask & ~PDU_LOCK_MASK_VALID) != 0 || LockMask == 0) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (((LockMask & PDU_LOCK_COMP_PARAM) && g.LockedParamCLL != 0 && g.LockedParamCLL != hCLL) ||
        ((LockMask & PDU_LOCK_TX_QUEUE) && g.LockedTxCLL != 0 && g.LockedTxCLL != hCLL)) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_RSC_LOCKED_BY_OTHER_CLL;
    }
    if (((LockMask & PDU_LOCK_COMP_PARAM) && g.LockedParamCLL == 0) ||
        ((LockMask & PDU_LOCK_TX_QUEUE) && g.LockedTxCLL == 0)) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_RSC_NOT_LOCKED;
    }

    if (LockMask & PDU_LOCK_COMP_PARAM) g.LockedParamCLL = 0;
    if (LockMask & PDU_LOCK_TX_QUEUE) g.LockedTxCLL = 0;
    c->LockMaskHeld &= ~LockMask;

    for (i = 0; i < MAX_CONNECTIONS; i++) {
        PDU_CONN_STATE *other = &g.Connections[i];
        if (other->InUse && other->hCLL != hCLL) {
            PushCllInfoEvent(other, PDU_INFO_RSC_LOCK_CHG, 0, &cbs);
        }
    }
    if (g.hWorkerWakeEvent) SetEvent(g.hWorkerWakeEvent);

    LeaveCriticalSection(&g.GlobalLock);
    cb_batch_fire(&cbs);
    return PDU_STATUS_NOERROR;
}

/* =========================================================================
 * 9.4.15 PDUGetComParam & 9.4.16 PDUSetComParam
 * ========================================================================= */
PDU_API T_PDU_ERROR PDU_CALL PDUGetComParam(
    UNUM32           hMod,
    UNUM32           hCLL,
    UNUM32           ParamId,
    PDU_PARAM_ITEM **pParamItem)
{
    PDU_CONN_STATE *c;
    const MDF_COMPARAM_DEF *def;
    PDU_PARAM_ITEM *src;
    PDU_PARAM_ITEM *out;

    EnterCriticalSection(&g.GlobalLock);
    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pParamItem || ParamId == 0 || ParamId == PDU_ID_UNDEF) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }
    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }

    def = FindComParamDef(ParamId);
    if (!def) {
        LOG1("PDUGetComParam: unknown ParamId=%u on hCLL=%u", ParamId, hCLL);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }

    src = CpBuffer_Find(&c->WorkingCP, ParamId);
    if (!src) {
        LOG1("PDUGetComParam: unsupported ParamId=%u on hCLL=%u", ParamId, hCLL);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_COMPARAM_NOT_SUPPORTED;
    }

    out = (PDU_PARAM_ITEM *)calloc(1, sizeof(PDU_PARAM_ITEM));
    if (!out || !DeepCopyParam(out, src)) {
        if (out) free(out);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_FCT_FAILED;
    }

    *pParamItem = out;
    LOG1("PDUGetComParam: hCLL=%u ParamId=%u (%s)", hCLL, ParamId, def->ShortName);
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUSetComParam(
    UNUM32          hMod,
    UNUM32          hCLL,
    PDU_PARAM_ITEM *pParamItem)
{
    PDU_CONN_STATE *c;
    const MDF_COMPARAM_DEF *def;
    PDU_PARAM_ITEM *dst;
    PDU_PARAM_ITEM tmp;

    EnterCriticalSection(&g.GlobalLock);
    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pParamItem || !pParamItem->pComParamData) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }
    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }

    def = FindComParamDef(pParamItem->ComParamId);
    if (!def) {
        LOG1("PDUSetComParam: unsupported ParamId=%u", pParamItem->ComParamId);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_COMPARAM_NOT_SUPPORTED;
    }
    if (def->ParamClass == PDU_PC_BUSTYPE && g.LockedParamCLL != 0 && g.LockedParamCLL != hCLL) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_COMPARAM_LOCKED;
    }

    dst = CpBuffer_Find(&c->WorkingCP, pParamItem->ComParamId);
    if (!dst) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_COMPARAM_NOT_SUPPORTED;
    }

    memset(&tmp, 0, sizeof(tmp));
    if (!DeepCopyParam(&tmp, pParamItem)) {
        LOG1("PDUSetComParam: DeepCopyParam failed ParamId=%u dt=0x%X", pParamItem->ComParamId, pParamItem->ComParamDataType);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_FCT_FAILED;
    }
    tmp.ComParamClass = def->ParamClass;

    FreeParamData(dst);
    *dst = tmp;

    LOG1("PDUSetComParam: hCLL=%u ParamId=%u (%s) Val=%u",
        hCLL, def->ComParamId, def->ShortName, ReadParamU32(dst, 0));
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

/* =========================================================================
 * 9.4.27 PDUGetUniqueRespIdTable & 9.4.28 PDUSetUniqueRespIdTable
 * ========================================================================= */
PDU_API T_PDU_ERROR PDU_CALL PDUGetUniqueRespIdTable(
    UNUM32                          hMod,
    UNUM32                          hCLL,
    PDU_UNIQUE_RESP_ID_TABLE_ITEM **pUniqueRespIdTable)
{
    PDU_CONN_STATE *c;
    PDU_UNIQUE_RESP_ID_TABLE_ITEM *out;

    LOG1("PDUGetUniqueRespIdTable: hMod=%u hCLL=%u", hMod, hCLL);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pUniqueRespIdTable) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }
    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }

    if (!c->pWorkingURID) {
        c->pWorkingURID = CreateDefaultURIDTemplate();
    }
    out = CloneURIDTableItem(c->pWorkingURID);
    if (!out) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_FCT_FAILED;
    }

    *pUniqueRespIdTable = out;
    LOG1("PDUGetUniqueRespIdTable: EXIT OK NumEntries=%u", out->NumEntries);
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUSetUniqueRespIdTable(
    UNUM32                         hMod,
    UNUM32                         hCLL,
    PDU_UNIQUE_RESP_ID_TABLE_ITEM *pUniqueRespIdTable)
{
    PDU_CONN_STATE *c;
    PDU_UNIQUE_RESP_ID_TABLE_ITEM *copy;
    UNUM32 i, p;

    LOG1("PDUSetUniqueRespIdTable: hMod=%u hCLL=%u pTable=%p", hMod, hCLL, pUniqueRespIdTable);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pUniqueRespIdTable ||
        (pUniqueRespIdTable->NumEntries > 0 && !pUniqueRespIdTable->pUniqueData)) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }
    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (c->BusTypeId != BUSTYPE_J1850_VPW) {
        LOG1("PDUSetUniqueRespIdTable: Rejecting non-VPW auxiliary bus=0x%08X on hCLL=%u", c->BusTypeId, hCLL);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_COMPARAM_NOT_SUPPORTED;
    }

    /* 9.4.28.2(b) & Table 37: Verify all ComParams belong to PDU_PC_UNIQUE_ID */
    for (i = 0; i < pUniqueRespIdTable->NumEntries; i++) {
        PDU_ECU_UNIQUE_RESP_DATA *e = &pUniqueRespIdTable->pUniqueData[i];
        if (e->NumParamItems > 0 && !e->pParams) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        for (p = 0; p < e->NumParamItems; p++) {
            PDU_PARAM_ITEM *pi = &e->pParams[p];
            int knownParam = (FindComParamDef(pi->ComParamId) != NULL);
            if ((!IsUridParamId(pi->ComParamId) && !(knownParam && pi->ComParamClass == PDU_PC_UNIQUE_ID)) ||
                (pi->ComParamClass != PDU_PC_UNIQUE_ID && pi->ComParamClass != PDU_PC_COM)) {
                LOG1("PDUSetUniqueRespIdTable: invalid ComParamId=%u class=%u",
                    pi->ComParamId, pi->ComParamClass);
                LeaveCriticalSection(&g.GlobalLock);
                return PDU_ERR_COMPARAM_NOT_SUPPORTED;
            }
        }
    }

    /* 9.4.28.2(c) & 9.4.28.2.1: Store in Working buffer ONLY (promoted on PDUConnect / UPDATEPARAM) */
    copy = CloneURIDTableItem(pUniqueRespIdTable);
    if (!copy) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_FCT_FAILED;
    }

    if (c->pWorkingURID) {
        FreeURIDTableItem(c->pWorkingURID);
    }
    c->pWorkingURID = copy;
    c->URIDSetByApp = 1;

    LOG1("PDUSetUniqueRespIdTable: Stored %u entries into Working buffer", copy->NumEntries);
    LeaveCriticalSection(&g.GlobalLock);
    return PDU_STATUS_NOERROR;
}

/* =========================================================================
 * 9.4.17 PDUStartComPrimitive & 9.4.18 PDUCancelComPrimitive
 * ========================================================================= */
PDU_API T_PDU_ERROR PDU_CALL PDUStartComPrimitive(
    UNUM32             hMod,
    UNUM32             hCLL,
    UNUM32             CoPType,
    UNUM32             CoPDataSize,
    UNUM8             *pCoPData,
    PDU_COP_CTRL_DATA *pCopCtrlData,
    void              *pCoPTag,
    UNUM32            *phCoP)
{
    CB_BATCH cbs;
    PDU_CONN_STATE *c;
    COP_SLOT *cop = NULL;
    UNUM32 hNewCoP;
    int i;

    LOG1("PDUStartComPrimitive: hMod=%u hCLL=%u Type=0x%04X Size=%u pCtrl=%p pTag=%p",
        hMod, hCLL, CoPType, CoPDataSize, pCopCtrlData, pCoPTag);

    cb_batch_init(&cbs);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!phCoP) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (CoPDataSize > 0 && !pCoPData) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (CoPType < PDU_COPT_STARTCOMM || CoPType > PDU_COPT_RESTORE_PARAM) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if ((CoPType == PDU_COPT_SENDRECV || CoPType == PDU_COPT_DELAY) && !pCopCtrlData) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (c->CllState == PDU_CLLST_OFFLINE) {
        if (c->BusTypeId != BUSTYPE_J1850_VPW &&
            (CoPType == PDU_COPT_UPDATEPARAM || CoPType == PDU_COPT_STOPCOMM)) {
            hNewCoP = g.NextCoPHandle++;
            if (g.NextCoPHandle == 0 || g.NextCoPHandle >= PDU_ID_UNDEF) g.NextCoPHandle = 1;
            *phCoP = hNewCoP;
            RecordFinishedCoP(c, hNewCoP, PDU_COPST_FINISHED);
            if (!c->SuppressExecuting) {
                PushCllStatusEvent(c, hNewCoP, pCoPTag, PDU_COPST_EXECUTING, &cbs);
            }
            PushCllStatusEvent(c, hNewCoP, pCoPTag, PDU_COPST_FINISHED, &cbs);
            LeaveCriticalSection(&g.GlobalLock);
            cb_batch_fire(&cbs);
            return PDU_STATUS_NOERROR;
        }
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_CLL_NOT_CONNECTED;
    }

    /* Check resource lock if transmitting */
    if (pCopCtrlData && pCopCtrlData->NumSendCycles != 0 &&
        g.LockedTxCLL != 0 && g.LockedTxCLL != hCLL) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_RSC_LOCKED_BY_OTHER_CLL;
    }

    /* Find a free CoP slot on this CLL */
    for (i = 0; i < MAX_COPS_PER_CLL; i++) {
        if (!c->CoPs[i].InUse) {
            cop = &c->CoPs[i];
            break;
        }
    }
    if (!cop) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_TX_QUEUE_FULL;
    }

    memset(cop, 0, sizeof(COP_SLOT));
    hNewCoP = g.NextCoPHandle++;
    if (g.NextCoPHandle == 0 || g.NextCoPHandle >= PDU_ID_UNDEF) {
        g.NextCoPHandle = 1;
    }

    cop->InUse = 1;
    cop->hCoP = hNewCoP;
    cop->CoPType = CoPType;
    cop->State = PDU_COPST_IDLE;
    cop->pCoPTag = pCoPTag;

    if (CoPDataSize > 0 && pCoPData) {
        cop->pCoPData = (UNUM8 *)calloc(1, CoPDataSize);
        if (!cop->pCoPData) {
            FreeCoPSlot(cop);
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_FCT_FAILED;
        }
        memcpy(cop->pCoPData, pCoPData, CoPDataSize);
        cop->CoPDataSize = CoPDataSize;
    }

    if (pCopCtrlData && CoPType != PDU_COPT_UPDATEPARAM && CoPType != PDU_COPT_RESTORE_PARAM) {
        UNUM32 e;
        cop->TimeMs = pCopCtrlData->Time;
        cop->NumSendCycles = pCopCtrlData->NumSendCycles;
        cop->NumReceiveCycles = pCopCtrlData->NumReceiveCycles;
        cop->TempParamUpdate = pCopCtrlData->TempParamUpdate;

        if (pCopCtrlData->TxFlag.NumFlagBytes > 0 && pCopCtrlData->TxFlag.pFlagData) {
            UNUM32 nfb = (pCopCtrlData->TxFlag.NumFlagBytes > 4) ? 4 : pCopCtrlData->TxFlag.NumFlagBytes;
            memcpy(cop->TxFlagBytes, pCopCtrlData->TxFlag.pFlagData, nfb);
            /* Table D.4: Byte 0 Bit 5 (0x20) = ENABLE_EXTRA_INFO */
            cop->EnableExtraInfo = (cop->TxFlagBytes[0] & 0x20) != 0;
        }

        if (pCopCtrlData->NumPossibleExpectedResponses > 0 && pCopCtrlData->pExpectedResponseArray) {
            cop->NumExpResp = pCopCtrlData->NumPossibleExpectedResponses;
            cop->pExpResp = (PDU_EXP_RESP_DATA *)calloc(cop->NumExpResp, sizeof(PDU_EXP_RESP_DATA));
            if (!cop->pExpResp) {
                FreeCoPSlot(cop);
                LeaveCriticalSection(&g.GlobalLock);
                return PDU_ERR_FCT_FAILED;
            }
            for (e = 0; e < cop->NumExpResp; e++) {
                const PDU_EXP_RESP_DATA *se = &pCopCtrlData->pExpectedResponseArray[e];
                PDU_EXP_RESP_DATA *de = &cop->pExpResp[e];
                de->ResponseType = se->ResponseType;
                de->AcceptanceId = se->AcceptanceId;
                de->NumMaskPatternBytes = se->NumMaskPatternBytes;
                if (se->NumMaskPatternBytes > 0 && se->pMaskData && se->pPatternData) {
                    de->pMaskData = (UNUM8 *)calloc(1, se->NumMaskPatternBytes);
                    de->pPatternData = (UNUM8 *)calloc(1, se->NumMaskPatternBytes);
                    if (!de->pMaskData || !de->pPatternData) {
                        FreeCoPSlot(cop);
                        LeaveCriticalSection(&g.GlobalLock);
                        return PDU_ERR_FCT_FAILED;
                    }
                    memcpy(de->pMaskData, se->pMaskData, se->NumMaskPatternBytes);
                    memcpy(de->pPatternData, se->pPatternData, se->NumMaskPatternBytes);
                }
                de->NumUniqueRespIds = se->NumUniqueRespIds;
                if (se->NumUniqueRespIds > 0 && se->pUniqueRespIds) {
                    de->pUniqueRespIds = (UNUM32 *)calloc(se->NumUniqueRespIds, sizeof(UNUM32));
                    if (!de->pUniqueRespIds) {
                        FreeCoPSlot(cop);
                        LeaveCriticalSection(&g.GlobalLock);
                        return PDU_ERR_FCT_FAILED;
                    }
                    memcpy(de->pUniqueRespIds, se->pUniqueRespIds, se->NumUniqueRespIds * sizeof(UNUM32));
                }
                if (cop->NumReceiveCycles != 0) {
                    logmsg("  ExpResp[%u]: type=%u accId=%u mpLen=%u mask=[%02X %02X %02X %02X] pat=[%02X %02X %02X %02X] nUrid=%u urid0=0x%08X",
                        e, de->ResponseType, de->AcceptanceId, de->NumMaskPatternBytes,
                        (de->NumMaskPatternBytes > 0 && de->pMaskData) ? de->pMaskData[0] : 0,
                        (de->NumMaskPatternBytes > 1 && de->pMaskData) ? de->pMaskData[1] : 0,
                        (de->NumMaskPatternBytes > 2 && de->pMaskData) ? de->pMaskData[2] : 0,
                        (de->NumMaskPatternBytes > 3 && de->pMaskData) ? de->pMaskData[3] : 0,
                        (de->NumMaskPatternBytes > 0 && de->pPatternData) ? de->pPatternData[0] : 0,
                        (de->NumMaskPatternBytes > 1 && de->pPatternData) ? de->pPatternData[1] : 0,
                        (de->NumMaskPatternBytes > 2 && de->pPatternData) ? de->pPatternData[2] : 0,
                        (de->NumMaskPatternBytes > 3 && de->pPatternData) ? de->pPatternData[3] : 0,
                        de->NumUniqueRespIds,
                        (de->NumUniqueRespIds > 0 && de->pUniqueRespIds) ? de->pUniqueRespIds[0] : 0);
                }
            }
        }
    }

    /*
     * 9.4.15.8 & 11.1.4.17 TempParamUpdate handling (Table 24 Step 7 & 7.1):
     * - Attach Working (excluding physical/TP) if TempParamUpdate != 0, else attach Active.
     * - If TempParamUpdate != 0, immediately restore Working from Active before returning!
     */
    BuildCpSnapshot(&cop->Snap, &c->WorkingCP, &c->ActiveCP, cop->TempParamUpdate != 0);
    if (cop->TempParamUpdate != 0) {
        CpBuffer_Copy(&c->WorkingCP, &c->ActiveCP, 1);
    }

    *phCoP = hNewCoP;
    LOG1("PDUStartComPrimitive: Queued hCoP=%u Type=0x%04X Send=%d Recv=%d ExpResp=%u",
        hNewCoP, CoPType, cop->NumSendCycles, cop->NumReceiveCycles, cop->NumExpResp);

    /* Immediately step CLL primitives so synchronous/immediate transitions & SendOnly finish without latency */
    StepCllPrimitives(c, GetTimestampUs64(), &cbs);
    if (g.hWorkerWakeEvent) SetEvent(g.hWorkerWakeEvent);

    LeaveCriticalSection(&g.GlobalLock);
    cb_batch_fire(&cbs);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUCancelComPrimitive(UNUM32 hMod, UNUM32 hCLL, UNUM32 hCoP)
{
    CB_BATCH cbs;
    PDU_CONN_STATE *c;
    T_PDU_STATUS finState = 0;
    int i;

    LOG1("PDUCancelComPrimitive: hMod=%u hCLL=%u hCoP=%u", hMod, hCLL, hCoP);
    cb_batch_init(&cbs);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (c->CllState == PDU_CLLST_OFFLINE) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_CLL_NOT_CONNECTED;
    }

    for (i = 0; i < MAX_COPS_PER_CLL; i++) {
        COP_SLOT *cop = &c->CoPs[i];
        if (cop->InUse && cop->hCoP == hCoP) {
            RecordFinishedCoP(c, hCoP, PDU_COPST_CANCELLED);
            PushCllStatusEvent(c, hCoP, cop->pCoPTag, PDU_COPST_CANCELLED, &cbs);
            FreeCoPSlot(cop);
            LeaveCriticalSection(&g.GlobalLock);
            cb_batch_fire(&cbs);
            LOG1("PDUCancelComPrimitive: Cancelled hCoP=%u", hCoP);
            return PDU_STATUS_NOERROR;
        }
    }

    /* 9.4.18.2(d): If already in PDU_COPST_FINISHED status, return NOERROR */
    if (LookupFinishedCoP(c, hCoP, &finState) && finState == PDU_COPST_FINISHED) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;
    }

    LeaveCriticalSection(&g.GlobalLock);
    return PDU_ERR_INVALID_HANDLE;
}

/* =========================================================================
 * 9.4.21 PDURegisterEventCallback, 9.4.19 PDUGetEventItem, 9.4.20 PDUDestroyItem
 * ========================================================================= */
PDU_API T_PDU_ERROR PDU_CALL PDURegisterEventCallback(
    UNUM32      hMod,
    UNUM32      hCLL,
    CALLBACKFNC EventCallbackFunction)
{
    CB_BATCH cbs;
    PDU_CONN_STATE *c;

    LOG1("PDURegisterEventCallback: hMod=0x%08X hCLL=0x%08X cb=%p",
        hMod, hCLL, EventCallbackFunction);

    cb_batch_init(&cbs);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }

    /* 9.4.21.4: If hMod == PDU_HANDLE_UNDEF, hCLL is ignored -> System callback */
    if (hMod == PDU_HANDLE_UNDEF) {
        g.SystemCallback = EventCallbackFunction;
        if (EventCallbackFunction && !evq_is_empty(&g.SystemEvtQ)) {
            cb_batch_add(&cbs, EventCallbackFunction, PDU_EVT_DATA_AVAILABLE,
                PDU_HANDLE_UNDEF, PDU_HANDLE_UNDEF, NULL, g.pAPITag);
        }
        LeaveCriticalSection(&g.GlobalLock);
        cb_batch_fire(&cbs);
        return PDU_STATUS_NOERROR;
    }

    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    /* Module callback */
    if (hCLL == PDU_HANDLE_UNDEF) {
        g.ModuleCallback = EventCallbackFunction;
        if (EventCallbackFunction && !evq_is_empty(&g.ModuleEvtQ)) {
            cb_batch_add(&cbs, EventCallbackFunction, PDU_EVT_DATA_AVAILABLE,
                g.ModuleHandle, PDU_HANDLE_UNDEF, NULL, g.pAPITag);
        }
        LeaveCriticalSection(&g.GlobalLock);
        cb_batch_fire(&cbs);
        return PDU_STATUS_NOERROR;
    }

    /* ComLogicalLink callback */
    c = GetConn(hCLL);
    if (!c) {
        /* Tech2Win quirk (mdi2_shim.log line 1038): calls RegisterEventCallback(NULL) after DestroyCLL */
        if (EventCallbackFunction == NULL) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_STATUS_NOERROR;
        }
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }

    /* 9.4.21.5 Table 30: Registering a new callback on a non-OFFLINE CLL returns PDU_ERR_CLL_CONNECTED */
    if (EventCallbackFunction != NULL && c->CllState != PDU_CLLST_OFFLINE) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_CLL_CONNECTED;
    }

    c->EventCallback = EventCallbackFunction;
    if (EventCallbackFunction && !evq_is_empty(&c->EvtQ)) {
        cb_batch_add(&cbs, EventCallbackFunction, PDU_EVT_DATA_AVAILABLE,
            c->hMod, c->hCLL, c->pCllTag, g.pAPITag);
    }

    LeaveCriticalSection(&g.GlobalLock);
    cb_batch_fire(&cbs);
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUGetEventItem(
    UNUM32           hMod,
    UNUM32           hCLL,
    PDU_EVENT_ITEM **pEventItem)
{
    PDU_CONN_STATE *c;
    PDU_EVENT_ITEM *ev = NULL;

    EnterCriticalSection(&g.GlobalLock);
    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pEventItem) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_PARAMETERS;
    }
    *pEventItem = NULL;

    /* 9.4.19.4: System event queue if hMod == PDU_HANDLE_UNDEF (hCLL ignored) */
    if (hMod == PDU_HANDLE_UNDEF) {
        ev = evq_pop(&g.SystemEvtQ);
        LeaveCriticalSection(&g.GlobalLock);
        if (!ev) return PDU_ERR_EVENT_QUEUE_EMPTY;
        *pEventItem = ev;
        return PDU_STATUS_NOERROR;
    }

    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    /* Module event queue */
    if (hCLL == PDU_HANDLE_UNDEF) {
        ev = evq_pop(&g.ModuleEvtQ);
        LeaveCriticalSection(&g.GlobalLock);
        if (!ev) return PDU_ERR_EVENT_QUEUE_EMPTY;
        *pEventItem = ev;
        LOG1("PDUGetEventItem: Module event type=0x%04X", ev->ItemType);
        return PDU_STATUS_NOERROR;
    }

    /* CLL event queue */
    c = GetConn(hCLL);
    if (!c) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }

    ev = evq_pop(&c->EvtQ);
    LeaveCriticalSection(&g.GlobalLock);

    if (!ev) {
        return PDU_ERR_EVENT_QUEUE_EMPTY;
    }

    /* Preserve ev->pCoPTag from PDUStartComPrimitive! */
    *pEventItem = ev;
    LOG1("PDUGetEventItem: CLL=%u type=0x%04X hCop=0x%08X", hCLL, ev->ItemType, ev->hCop);
    return PDU_STATUS_NOERROR;
}

static int IsKnownItemType(T_PDU_IT t)
{
    switch (t) {
    case PDU_IT_IO_UNUM32:
    case PDU_IT_IO_PROG_VOLTAGE:
    case PDU_IT_IO_BYTEARRAY:
    case PDU_IT_IO_FILTER:
    case PDU_IT_IO_EVENT_QUEUE_PROPERTY:
    case PDU_IT_RSC_STATUS:
    case PDU_IT_PARAM:
    case PDU_IT_RESULT:
    case PDU_IT_STATUS:
    case PDU_IT_ERROR:
    case PDU_IT_INFO:
    case PDU_IT_RSC_ID:
    case PDU_IT_RSC_CONFLICT:
    case PDU_IT_MODULE_ID:
    case PDU_IT_UNIQUE_RESP_ID_TABLE:
    case PDU_IT_DEVICE_ID:
        return 1;
    default:
        return 0;
    }
}

static void DestroyItemInternal(PDU_ITEM *pItem)
{
    UNUM32 i;
    if (!pItem) return;

    switch (pItem->ItemType) {
    case PDU_IT_IO_UNUM32:
    case PDU_IT_IO_PROG_VOLTAGE:
    case PDU_IT_IO_EVENT_QUEUE_PROPERTY: {
        PDU_DATA_ITEM *di = (PDU_DATA_ITEM *)pItem;
        if (di->pData) free(di->pData);
        free(di);
        break;
    }
    case PDU_IT_IO_BYTEARRAY: {
        PDU_DATA_ITEM *di = (PDU_DATA_ITEM *)pItem;
        if (di->pData) {
            PDU_IO_BYTEARRAY_DATA *ba = (PDU_IO_BYTEARRAY_DATA *)di->pData;
            if (ba->pData) free(ba->pData);
            free(ba);
        }
        free(di);
        break;
    }
    case PDU_IT_IO_FILTER: {
        PDU_DATA_ITEM *di = (PDU_DATA_ITEM *)pItem;
        if (di->pData) {
            PDU_IO_FILTER_LIST *fl = (PDU_IO_FILTER_LIST *)di->pData;
            if (fl->pFilterData) free(fl->pFilterData);
            free(fl);
        }
        free(di);
        break;
    }
    case PDU_IT_RSC_STATUS: {
        PDU_RSC_STATUS_ITEM *rs = (PDU_RSC_STATUS_ITEM *)pItem;
        if (rs->pResourceStatusData) free(rs->pResourceStatusData);
        free(rs);
        break;
    }
    case PDU_IT_PARAM: {
        PDU_PARAM_ITEM *pi = (PDU_PARAM_ITEM *)pItem;
        FreeParamData(pi);
        free(pi);
        break;
    }
    case PDU_IT_RESULT: {
        PDU_EVENT_ITEM *ev = (PDU_EVENT_ITEM *)pItem;
        PDU_RESULT_DATA *r = (PDU_RESULT_DATA *)ev->pData;
        if (r) {
            if (r->RxFlag.pFlagData) free(r->RxFlag.pFlagData);
            if (r->TimestampFlags.pFlagData) free(r->TimestampFlags.pFlagData);
            if (r->pExtraInfo) {
                if (r->pExtraInfo->pHeaderBytes) free(r->pExtraInfo->pHeaderBytes);
                if (r->pExtraInfo->pFooterBytes) free(r->pExtraInfo->pFooterBytes);
                free(r->pExtraInfo);
            }
            if (r->pDataBytes) free(r->pDataBytes);
            free(r);
        }
        free(ev);
        break;
    }
    case PDU_IT_STATUS:
    case PDU_IT_ERROR:
    case PDU_IT_INFO: {
        PDU_EVENT_ITEM *ev = (PDU_EVENT_ITEM *)pItem;
        if (ev->pData) free(ev->pData);
        free(ev);
        break;
    }
    case PDU_IT_RSC_ID: {
        PDU_RSC_ID_ITEM *ri = (PDU_RSC_ID_ITEM *)pItem;
        if (ri->pResourceIdDataArray) {
            for (i = 0; i < ri->NumModules; i++) {
                if (ri->pResourceIdDataArray[i].pResourceIdArray) {
                    free(ri->pResourceIdDataArray[i].pResourceIdArray);
                }
            }
            free(ri->pResourceIdDataArray);
        }
        free(ri);
        break;
    }
    case PDU_IT_RSC_CONFLICT: {
        PDU_RSC_CONFLICT_ITEM *ci = (PDU_RSC_CONFLICT_ITEM *)pItem;
        if (ci->pRscConflictData) free(ci->pRscConflictData);
        free(ci);
        break;
    }
    case PDU_IT_MODULE_ID: {
        PDU_MODULE_ITEM *mi = (PDU_MODULE_ITEM *)pItem;
        if (mi->pModuleData) {
            for (i = 0; i < mi->NumEntries; i++) {
                if (mi->pModuleData[i].pVendorModuleName) free(mi->pModuleData[i].pVendorModuleName);
                if (mi->pModuleData[i].pVendorAdditionalInfo) free(mi->pModuleData[i].pVendorAdditionalInfo);
            }
            free(mi->pModuleData);
        }
        free(mi);
        break;
    }
    case PDU_IT_UNIQUE_RESP_ID_TABLE:
        FreeURIDTableItem((PDU_UNIQUE_RESP_ID_TABLE_ITEM *)pItem);
        break;

    case PDU_IT_DEVICE_ID: {
        PDU_DEVICE_ITEM *di = (PDU_DEVICE_ITEM *)pItem;
        if (di->pDeviceData) free(di->pDeviceData);
        free(di);
        break;
    }
    default:
        free(pItem);
        break;
    }
}

PDU_API T_PDU_ERROR PDU_CALL PDUDestroyItem(PDU_ITEM *pItem)
{
    if (!g.Constructed) {
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (!pItem || !IsKnownItemType(pItem->ItemType)) {
        return PDU_ERR_INVALID_PARAMETERS;
    }
    DestroyItemInternal(pItem);
    return PDU_STATUS_NOERROR;
}

/* =========================================================================
 * 9.4.4 & 9.5.1 - 9.5.18 PDUIoCtl
 * ========================================================================= */
static T_PDU_ERROR AllocIoCtlU32Output(UNUM32 val, PDU_DATA_ITEM **pOutputData)
{
    PDU_DATA_ITEM *item;
    UNUM32 *pv;
    if (!pOutputData) return PDU_ERR_INVALID_PARAMETERS;

    item = (PDU_DATA_ITEM *)calloc(1, sizeof(PDU_DATA_ITEM));
    pv = (UNUM32 *)calloc(1, sizeof(UNUM32));
    if (!item || !pv) {
        if (item) free(item);
        if (pv) free(pv);
        return PDU_ERR_FCT_FAILED;
    }
    *pv = val;
    item->ItemType = PDU_IT_IO_UNUM32;
    item->pData = pv;
    *pOutputData = item;
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUIoCtl(
    UNUM32          hMod,
    UNUM32          hCLL,
    UNUM32          IoCtlCommandId,
    PDU_DATA_ITEM  *pInputData,
    PDU_DATA_ITEM **pOutputData)
{
    CB_BATCH cbs;
    PDU_CONN_STATE *c = NULL;
    int i;

    LOG1("PDUIoCtl: hMod=0x%08X hCLL=0x%08X cmd=%u pIn=%p ppOut=%p",
        hMod, hCLL, IoCtlCommandId, pInputData, pOutputData);

    cb_batch_init(&cbs);
    EnterCriticalSection(&g.GlobalLock);

    if (!g.Constructed) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    }
    if (pOutputData) {
        *pOutputData = NULL;
    }
    if (g.NumModules == 0 || hMod != g.ModuleHandle) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_INVALID_HANDLE;
    }
    if (g.ModuleStatus != PDU_MODST_READY) {
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_MODULE_NOT_CONNECTED;
    }

    switch (IoCtlCommandId) {
    /* 9.5.2 PDU_IOCTL_RESET (Module target) */
    case PDU_IOCTL_RESET:
        for (i = 0; i < MAX_CONNECTIONS; i++) {
            if (g.Connections[i].InUse) {
                DestroyCllSlot(&g.Connections[i], NULL);
            }
        }
        evq_clear(&g.ModuleEvtQ);
        Timestamp_Reset();
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;

    /* 9.5.7 PDU_IOCTL_READ_VBATT (Module target) */
    case PDU_IOCTL_READ_VBATT: {
        unsigned long vbatt = 12600UL;
        long jr = -1;
        T_PDU_ERROR err;

        if (!pOutputData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        if (g.DeviceOpen && g.pfIoctl) {
            jr = g.pfIoctl(g.J2534DeviceID, IOCTL_READ_VBATT, NULL, &vbatt);
            if (jr != J2534_STATUS_NOERROR) {
                /* Legacy SM2 fallback ID 12 */
                jr = g.pfIoctl(g.J2534DeviceID, 12UL, NULL, &vbatt);
            }
            if (jr != J2534_STATUS_NOERROR || vbatt == 0) {
                vbatt = 12600UL;
            }
        }
        err = AllocIoCtlU32Output((UNUM32)vbatt, pOutputData);
        LOG1("PDUIoCtl: READ_VBATT -> %lu mV", vbatt);
        LeaveCriticalSection(&g.GlobalLock);
        return err;
    }

    /* 9.5.8 PDU_IOCTL_SET_PROG_VOLTAGE */
    case PDU_IOCTL_SET_PROG_VOLTAGE:
        if (!pInputData || pInputData->ItemType != PDU_IT_IO_PROG_VOLTAGE || !pInputData->pData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;

    /* 9.5.9 PDU_IOCTL_READ_PROG_VOLTAGE */
    case PDU_IOCTL_READ_PROG_VOLTAGE: {
        unsigned long pv = 0;
        T_PDU_ERROR err;
        if (!pOutputData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        if (g.DeviceOpen && g.pfIoctl) {
            g.pfIoctl(g.J2534DeviceID, IOCTL_READ_PROG_VOLTAGE, NULL, &pv);
        }
        err = AllocIoCtlU32Output((UNUM32)pv, pOutputData);
        LeaveCriticalSection(&g.GlobalLock);
        return err;
    }

    /* 9.5.10 PDU_IOCTL_GENERIC */
    case PDU_IOCTL_GENERIC:
        if (!pInputData || pInputData->ItemType != PDU_IT_IO_BYTEARRAY || !pInputData->pData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;

    /* 9.5.12 PDU_IOCTL_GET_CABLE_ID */
    case PDU_IOCTL_GET_CABLE_ID: {
        T_PDU_ERROR err;
        if (!pOutputData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        err = AllocIoCtlU32Output(1UL, pOutputData);
        LeaveCriticalSection(&g.GlobalLock);
        return err;
    }

    /* 9.5.18 PDU_IOCTL_READ_IGNITION_SENSE_STATE */
    case PDU_IOCTL_READ_IGNITION_SENSE: {
        T_PDU_ERROR err;
        if (!pOutputData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        err = AllocIoCtlU32Output(1UL, pOutputData);
        LeaveCriticalSection(&g.GlobalLock);
        return err;
    }

    /* 9.5.3 PDU_IOCTL_CLEAR_TX_QUEUE (Link target) */
    case PDU_IOCTL_CLEAR_TX_QUEUE:
    case PDU_IOCTL_CLEAR_TX_PENDING:
        c = GetConn(hCLL);
        if (!c) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        for (i = 0; i < MAX_COPS_PER_CLL; i++) {
            if (c->CoPs[i].InUse && c->CoPs[i].NumSendCycles != 0) {
                /* 9.5.3: Destroyed internally; subsequent calls with handle report INVALID_HANDLE */
                FreeCoPSlot(&c->CoPs[i]);
            }
        }
        if (g.VpwChannelOpen && g.pfIoctl) {
            g.pfIoctl(g.VpwChannelID, IOCTL_CLEAR_TX_BUFFER, NULL, NULL);
        }
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;

    /* 9.5.4 PDU_IOCTL_SUSPEND_TX_QUEUE (Link target) */
    case PDU_IOCTL_SUSPEND_TX_QUEUE:
        c = GetConn(hCLL);
        if (!c) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        c->TxQueueSuspended = 1;
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;

    /* 9.5.5 PDU_IOCTL_RESUME_TX_QUEUE (Link target) */
    case PDU_IOCTL_RESUME_TX_QUEUE:
        c = GetConn(hCLL);
        if (!c) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        c->TxQueueSuspended = 0;
        StepCllPrimitives(c, GetTimestampUs64(), &cbs);
        if (g.hWorkerWakeEvent) SetEvent(g.hWorkerWakeEvent);
        LeaveCriticalSection(&g.GlobalLock);
        cb_batch_fire(&cbs);
        return PDU_STATUS_NOERROR;

    /* 9.5.6 PDU_IOCTL_CLEAR_RX_QUEUE (Link target — clears CLL EventQueue!) */
    case PDU_IOCTL_CLEAR_RX_QUEUE:
        c = GetConn(hCLL);
        if (!c) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        evq_clear(&c->EvtQ);
        if (g.VpwChannelOpen && g.pfIoctl && g.VpwOnlineCount <= 1) {
            g.pfIoctl(g.VpwChannelID, IOCTL_CLEAR_RX_BUFFER, NULL, NULL);
        }
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;

    /* 9.5.11 PDU_IOCTL_SET_BUFFER_SIZE (Link target) */
    case PDU_IOCTL_SET_BUFFER_SIZE:
        c = GetConn(hCLL);
        if (!c) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        if (!pInputData || pInputData->ItemType != PDU_IT_IO_UNUM32 || !pInputData->pData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        c->MaxRxBufferSize = *(UNUM32 *)pInputData->pData;
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;

    /* 9.5.13 PDU_IOCTL_START_MSG_FILTER (Link target) */
    case PDU_IOCTL_START_MSG_FILTER: {
        PDU_IO_FILTER_LIST *inList;
        UNUM32 fIdx;

        c = GetConn(hCLL);
        if (!c) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        if (!pInputData || pInputData->ItemType != PDU_IT_IO_FILTER || !pInputData->pData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        inList = (PDU_IO_FILTER_LIST *)pInputData->pData;
        if (inList->NumFilterEntries == 0 || !inList->pFilterData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }

        if (!c->pActiveFilters) {
            c->pActiveFilters = (PDU_IO_FILTER_LIST *)calloc(1, sizeof(PDU_IO_FILTER_LIST));
            if (!c->pActiveFilters) {
                LeaveCriticalSection(&g.GlobalLock);
                return PDU_ERR_FCT_FAILED;
            }
        }

        /* Merge/replace by FilterNumber per 11.1.4.3.5 */
        for (fIdx = 0; fIdx < inList->NumFilterEntries; fIdx++) {
            const PDU_IO_FILTER_DATA *nf = &inList->pFilterData[fIdx];
            int replaced = 0;
            UNUM32 k;
            for (k = 0; k < c->pActiveFilters->NumFilterEntries; k++) {
                if (c->pActiveFilters->pFilterData[k].FilterNumber == nf->FilterNumber) {
                    c->pActiveFilters->pFilterData[k] = *nf;
                    replaced = 1;
                    break;
                }
            }
            if (!replaced) {
                UNUM32 newCnt = c->pActiveFilters->NumFilterEntries + 1;
                PDU_IO_FILTER_DATA *newArr = (PDU_IO_FILTER_DATA *)realloc(
                    c->pActiveFilters->pFilterData, newCnt * sizeof(PDU_IO_FILTER_DATA));
                if (!newArr) {
                    LeaveCriticalSection(&g.GlobalLock);
                    return PDU_ERR_FCT_FAILED;
                }
                newArr[newCnt - 1] = *nf;
                c->pActiveFilters->pFilterData = newArr;
                c->pActiveFilters->NumFilterEntries = newCnt;
            }
            logmsg("  Filter[%u]: type=%u num=%u cmpSz=%u mask=[%02X %02X %02X %02X] pat=[%02X %02X %02X %02X]",
                fIdx, nf->FilterType, nf->FilterNumber, nf->FilterCompareSize,
                nf->FilterMaskMessage[0], nf->FilterMaskMessage[1], nf->FilterMaskMessage[2], nf->FilterMaskMessage[3],
                nf->FilterPatternMessage[0], nf->FilterPatternMessage[1], nf->FilterPatternMessage[2], nf->FilterPatternMessage[3]);
        }

        c->FilterOverrideByIoCtl = 1;
        if (c->BusTypeId == BUSTYPE_J1850_VPW) {
            EnsureHardwarePassAllFilter();
        }
        LOG1("PDUIoCtl: START_MSG_FILTER hCLL=%u activeCount=%u", hCLL, c->pActiveFilters->NumFilterEntries);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;
    }

    /* 9.5.14 PDU_IOCTL_STOP_MSG_FILTER (Link target) */
    case PDU_IOCTL_STOP_MSG_FILTER: {
        UNUM32 filterNum;
        UNUM32 k;
        int found = 0;

        c = GetConn(hCLL);
        if (!c) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        if (!pInputData || pInputData->ItemType != PDU_IT_IO_UNUM32 || !pInputData->pData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        filterNum = *(UNUM32 *)pInputData->pData;

        if (c->pActiveFilters && c->pActiveFilters->pFilterData) {
            for (k = 0; k < c->pActiveFilters->NumFilterEntries; k++) {
                if (c->pActiveFilters->pFilterData[k].FilterNumber == filterNum) {
                    UNUM32 rem = c->pActiveFilters->NumFilterEntries - k - 1;
                    if (rem > 0) {
                        memmove(&c->pActiveFilters->pFilterData[k],
                                &c->pActiveFilters->pFilterData[k + 1],
                                rem * sizeof(PDU_IO_FILTER_DATA));
                    }
                    c->pActiveFilters->NumFilterEntries--;
                    found = 1;
                    break;
                }
            }
        }
        c->FilterOverrideByIoCtl = 1;
        LeaveCriticalSection(&g.GlobalLock);
        return found ? PDU_STATUS_NOERROR : PDU_ERR_INVALID_PARAMETERS;
    }

    /* 9.5.15 PDU_IOCTL_CLEAR_MSG_FILTER (Link target) */
    case PDU_IOCTL_CLEAR_MSG_FILTER:
        c = GetConn(hCLL);
        if (!c) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        if (c->pActiveFilters) {
            if (c->pActiveFilters->pFilterData) free(c->pActiveFilters->pFilterData);
            free(c->pActiveFilters);
            c->pActiveFilters = NULL;
        }
        c->FilterOverrideByIoCtl = 1;
        LOG1("PDUIoCtl: CLEAR_MSG_FILTER hCLL=%u", hCLL);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;

    /* 9.5.16 PDU_IOCTL_SET_EVENT_QUEUE_PROPERTIES (Link target) */
    case PDU_IOCTL_SET_EVENT_QUEUE_PROPS: {
        PDU_IO_EVENT_QUEUE_PROPERTY_DATA *qp;
        c = GetConn(hCLL);
        if (!c) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        if (c->CllState != PDU_CLLST_OFFLINE) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_CLL_CONNECTED;
        }
        if (!pInputData || pInputData->ItemType != PDU_IT_IO_EVENT_QUEUE_PROPERTY || !pInputData->pData) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        qp = (PDU_IO_EVENT_QUEUE_PROPERTY_DATA *)pInputData->pData;
        if (qp->QueueMode > PDU_QUE_CIRCULAR) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_PARAMETERS;
        }
        EnterCriticalSection(&c->EvtQ.lock);
        c->EvtQ.maxSize = qp->QueueSize;
        c->EvtQ.mode = qp->QueueMode;
        LeaveCriticalSection(&c->EvtQ.lock);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;
    }

    /* 9.5.17 PDU_IOCTL_SEND_BREAK (Link target) */
    case PDU_IOCTL_SEND_BREAK:
        c = GetConn(hCLL);
        if (!c) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_INVALID_HANDLE;
        }
        if (c->CllState == PDU_CLLST_OFFLINE) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_CLL_NOT_CONNECTED;
        }
        if (g.LockedTxCLL != 0 && g.LockedTxCLL != hCLL) {
            LeaveCriticalSection(&g.GlobalLock);
            return PDU_ERR_RSC_LOCKED_BY_OTHER_CLL;
        }
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_STATUS_NOERROR;

    default:
        LOG1("PDUIoCtl: Unsupported IoCtlCommandId=0x%08X", IoCtlCommandId);
        LeaveCriticalSection(&g.GlobalLock);
        return PDU_ERR_ID_NOT_SUPPORTED;
    }
}

/* =========================================================================
 * Bosch / GM MDI Legacy & VCI Surface Stubs (preserved for ABI compatibility)
 * ========================================================================= */
PDU_API T_PDU_ERROR PDU_CALL PDUGetEventItems(void)
{
    LOG0("PDUGetEventItems: STUB");
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUDestroyItems(void)
{
    LOG0("PDUDestroyItems: STUB");
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUGetDeviceIds(UNUM32 hMod, PDU_DEVICE_ITEM **pDeviceIdList)
{
    PDU_DEVICE_ITEM *item;
    PDU_DEVICE_DATA *devs;

    LOG1("PDUGetDeviceIds: hMod=%u", hMod);
    if (!g.Constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    if (!pDeviceIdList) return PDU_ERR_INVALID_PARAMETERS;

    item = (PDU_DEVICE_ITEM *)calloc(1, sizeof(PDU_DEVICE_ITEM));
    if (!item) return PDU_ERR_FCT_FAILED;
    devs = (PDU_DEVICE_DATA *)calloc(1, sizeof(PDU_DEVICE_DATA));
    if (!devs) { free(item); return PDU_ERR_FCT_FAILED; }

    item->ItemType = PDU_IT_DEVICE_ID;
    item->NumEntries = 1;
    item->pDeviceData = devs;

    devs[0].hMod = g.ModuleHandle;
    devs[0].hDev = 0;
    devs[0].DeviceStatus = PDU_DEVST_AVAIL;

    *pDeviceIdList = item;
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUOpenDevice(UNUM32 hMod, UNUM32 hDev, UNUM32 *phDev)
{
    LOG1("PDUOpenDevice: hMod=%u hDev=%u", hMod, hDev);
    if (!g.Constructed) return PDU_ERR_PDUAPI_NOT_CONSTRUCTED;
    if (!phDev) return PDU_ERR_INVALID_PARAMETERS;
    if (hDev != 0) return PDU_ERR_INVALID_HANDLE;
    *phDev = 0;
    return PDU_STATUS_NOERROR;
}

PDU_API T_PDU_ERROR PDU_CALL PDUOpenResource(UNUM32 hMod, UNUM32 hRes, UNUM32 *pHConn)
{
    return PDUCreateComLogicalLink(hMod, NULL, hRes, NULL, pHConn, NULL);
}

PDU_API UNUM32 PDU_CALL VCIAPIDestruct(void)
{
    logmsg("VCIAPIDestruct: STUB");
    return 0;
}

PDU_API UNUM32 PDU_CALL VCIConnect(char *name, UNUM32 *hVci)
{
    logmsg("VCIConnect: STUB name=%s", name ? name : "(null)");
    if (hVci) *hVci = 1;
    return 0;
}

PDU_API UNUM32 PDU_CALL VCIConnectIP(char *addr, UNUM32 *hVci)
{
    logmsg("VCIConnectIP: STUB addr=%s", addr ? addr : "(null)");
    if (hVci) *hVci = 1;
    return 0;
}

PDU_API UNUM32 PDU_CALL VCIDisconnect(UNUM32 hVci)
{
    logmsg("VCIDisconnect: STUB hVci=%u", hVci);
    return 0;
}

PDU_API UNUM32 PDU_CALL VCIRegisterEventCallback(void *cb, void *ctx)
{
    logmsg("VCIRegisterEventCallback: STUB cb=%p ctx=%p", cb, ctx);
    return 0;
}

PDU_API UNUM32 PDU_CALL VCISetLogServer(char *addr, UNUM32 port)
{
    logmsg("VCISetLogServer: STUB addr=%s port=%u", addr ? addr : "(null)", port);
    return 0;
}

PDU_API UNUM32 PDU_CALL VCIStopLogging(void)
{
    logmsg("VCIStopLogging: STUB");
    return 0;
}

PDU_API UNUM32 PDU_CALL VCIGetLED(UNUM32 hVci, UNUM32 led, UNUM32 *state)
{
    logmsg("VCIGetLED: STUB hVci=%u led=%u", hVci, led);
    if (state) *state = 0;
    return 0;
}

PDU_API UNUM32 PDU_CALL VCIGetA2D(UNUM32 hVci, UNUM32 ch, UNUM32 *value)
{
    logmsg("VCIGetA2D: STUB hVci=%u ch=%u", hVci, ch);
    if (value) *value = 0;
    return 0;
}
