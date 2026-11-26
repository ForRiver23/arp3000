// 表结构装载规格：每张表的列、类型和模型字段一一对应。
// 字段名、顺序与 qt/src/model、qt/src/acquire 的结构体一致，列与导出一致。
// 改了模型字段时同步改这里，并跑 arp_config_load_check（它核对列数和查询结果）。

#include "table_specs.h"

namespace arp {
namespace config {

// 表 CFGSITE，主键 SITEID。
TableSpec<arp::CFGSITE> cfgSiteSpec() {
    TableSpec<arp::CFGSITE> spec;
    spec.tableName = "CFGSITE";
    spec.keyName = "SITEID";
    spec.ints = {
        {"SITEID", &arp::CFGSITE::SITEID},
        {"SITETYPE", &arp::CFGSITE::SITETYPE},
        {"SITEPARA", &arp::CFGSITE::SITEPARA}
    };
    spec.texts = {
        {"SITENAME", &arp::CFGSITE::SITENAME},
        {"GDJNAME", &arp::CFGSITE::GDJNAME}
    };
    return spec;
}

// 表 CFGBAY，主键 BAYID。
TableSpec<arp::CFGBAY> cfgBaySpec() {
    TableSpec<arp::CFGBAY> spec;
    spec.tableName = "CFGBAY";
    spec.keyName = "BAYID";
    spec.ints = {
        {"BAYID", &arp::CFGBAY::BAYID},
        {"SITEID", &arp::CFGBAY::SITEID},
        {"ABNORMALFLASHFLAG", &arp::CFGBAY::ABNORMALFLASHFLAG},
        {"BAYWFLOCKYXID", &arp::CFGBAY::BAYWFLOCKYXID}
    };
    spec.reals = {
        {"PT", &arp::CFGBAY::PT},
        {"CT", &arp::CFGBAY::CT}
    };
    spec.texts = {
        {"BAYNAME", &arp::CFGBAY::BAYNAME},
        {"BREAKEROPENALARMMSG", &arp::CFGBAY::BREAKEROPENALARMMSG}
    };
    return spec;
}

// 表 CFGEQUIP，主键 EQUIPID。
TableSpec<arp::CFGEQUIP> cfgEquipSpec() {
    TableSpec<arp::CFGEQUIP> spec;
    spec.tableName = "CFGEQUIP";
    spec.keyName = "EQUIPID";
    spec.ints = {
        {"EQUIPID", &arp::CFGEQUIP::EQUIPID},
        {"BAYID", &arp::CFGEQUIP::BAYID},
        {"SEQINBAY", &arp::CFGEQUIP::SEQINBAY},
        {"EQUIPTYPE", &arp::CFGEQUIP::EQUIPTYPE},
        {"CLOSETOTALSUM", &arp::CFGEQUIP::CLOSETOTALSUM},
        {"TRIPTOTALSUM", &arp::CFGEQUIP::TRIPTOTALSUM},
        {"FAULTTRIPTOTALSUM", &arp::CFGEQUIP::FAULTTRIPTOTALSUM},
        {"CHECKSUM", &arp::CFGEQUIP::CHECKSUM},
        {"SN", &arp::CFGEQUIP::SN},
        {"CLOSESUM", &arp::CFGEQUIP::CLOSESUM},
        {"TRIPSUM", &arp::CFGEQUIP::TRIPSUM},
        {"FAULTTRIPSUM", &arp::CFGEQUIP::FAULTTRIPSUM},
        {"ABNORMALFLASHFLAG", &arp::CFGEQUIP::ABNORMALFLASHFLAG},
        {"VOLTID", &arp::CFGEQUIP::VOLTID},
        {"PROPERTY", &arp::CFGEQUIP::PROPERTY},
        {"STATEYXID", &arp::CFGEQUIP::STATEYXID},
        {"SHOWRUNTIMELINKYCID", &arp::CFGEQUIP::SHOWRUNTIMELINKYCID},
        {"REALTIMEINSPECTONFLAG", &arp::CFGEQUIP::REALTIMEINSPECTONFLAG},
        {"EQUIPRUNWARNTIME", &arp::CFGEQUIP::EQUIPRUNWARNTIME},
        {"EQUIPRUNWARNLINKYXID", &arp::CFGEQUIP::EQUIPRUNWARNLINKYXID},
        {"ACCUMULATERUNTIME", &arp::CFGEQUIP::ACCUMULATERUNTIME},
        {"LASTSTATISTICEQUIPSTATE", &arp::CFGEQUIP::LASTSTATISTICEQUIPSTATE},
        {"SPECIALDXEQUIPID", &arp::CFGEQUIP::SPECIALDXEQUIPID},
        {"RELATEDDKEQUIPID", &arp::CFGEQUIP::RELATEDDKEQUIPID},
        {"MAINEQUIPFLAG", &arp::CFGEQUIP::MAINEQUIPFLAG},
        {"PATROLEQUIPFLAG", &arp::CFGEQUIP::PATROLEQUIPFLAG},
        {"LINKUNITID", &arp::CFGEQUIP::LINKUNITID}
    };
    spec.texts = {
        {"EQUIPNAME", &arp::CFGEQUIP::EQUIPNAME},
        {"EQUIPMONLABEL", &arp::CFGEQUIP::EQUIPMONLABEL},
        {"EQUIPDISPLABEL", &arp::CFGEQUIP::EQUIPDISPLABEL},
        {"PRODUCER", &arp::CFGEQUIP::PRODUCER},
        {"MODEL", &arp::CFGEQUIP::MODEL},
        {"WFEQUIPSN", &arp::CFGEQUIP::WFEQUIPSN},
        {"APPENDINFO1", &arp::CFGEQUIP::APPENDINFO1},
        {"APPENDINFO2", &arp::CFGEQUIP::APPENDINFO2}
    };
    spec.times = {
        {"USINGSTARTTIME", &arp::CFGEQUIP::USINGSTARTTIME},
        {"FACTORYDATE", &arp::CFGEQUIP::FACTORYDATE},
        {"LASTCHECKTIME", &arp::CFGEQUIP::LASTCHECKTIME},
        {"LASTSTATISTICTIME", &arp::CFGEQUIP::LASTSTATISTICTIME}
    };
    return spec;
}

// 表 RTUNITINFO，主键 UNITID。
TableSpec<arp::RTUNITINFO> rtUnitInfoSpec() {
    TableSpec<arp::RTUNITINFO> spec;
    spec.tableName = "RTUNITINFO";
    spec.keyName = "UNITID";
    spec.ints = {
        {"UNITID", &arp::RTUNITINFO::UNITID},
        {"SITEID", &arp::RTUNITINFO::SITEID},
        {"BAYID", &arp::RTUNITINFO::BAYID},
        {"NODEALIAID", &arp::RTUNITINFO::NODEALIAID},
        {"PORTLOGICID", &arp::RTUNITINFO::PORTLOGICID},
        {"MAINPORTINSECTID", &arp::RTUNITINFO::MAINPORTINSECTID},
        {"SLAVEPORTINSECTID", &arp::RTUNITINFO::SLAVEPORTINSECTID},
        {"COMMADDR", &arp::RTUNITINFO::COMMADDR},
        {"UNITINNODESEQID", &arp::RTUNITINFO::UNITINNODESEQID},
        {"UNITPARA", &arp::RTUNITINFO::UNITPARA},
        {"UNITMODELID", &arp::RTUNITINFO::UNITMODELID},
        {"UNITOPERPROP", &arp::RTUNITINFO::UNITOPERPROP},
        {"RETURNTYPE", &arp::RTUNITINFO::RETURNTYPE},
        {"ONLINESTATUS", &arp::RTUNITINFO::ONLINESTATUS},
        {"OFFLINETIMES", &arp::RTUNITINFO::OFFLINETIMES},
        {"AYXID", &arp::RTUNITINFO::AYXID},
        {"BYXID", &arp::RTUNITINFO::BYXID},
        {"AYXSTATUS", &arp::RTUNITINFO::AYXSTATUS},
        {"BYXSTAUTS", &arp::RTUNITINFO::BYXSTAUTS},
        {"POWERON", &arp::RTUNITINFO::POWERON},
        {"FILTERYX", &arp::RTUNITINFO::FILTERYX},
        {"DOUBLENET", &arp::RTUNITINFO::DOUBLENET},
        {"PORTA", &arp::RTUNITINFO::PORTA},
        {"PORTB", &arp::RTUNITINFO::PORTB},
        {"TCPORUDP", &arp::RTUNITINFO::TCPORUDP},
        {"PROTOCOL", &arp::RTUNITINFO::PROTOCOL},
        {"ACHANNELUSINGYXID", &arp::RTUNITINFO::ACHANNELUSINGYXID},
        {"BCHANNELUSINGYXID", &arp::RTUNITINFO::BCHANNELUSINGYXID},
        {"CYXID", &arp::RTUNITINFO::CYXID},
        {"CYXSTATUS", &arp::RTUNITINFO::CYXSTATUS},
        {"PORTC", &arp::RTUNITINFO::PORTC},
        {"CCHANNELUSINGYXID", &arp::RTUNITINFO::CCHANNELUSINGYXID},
        {"SECTID", &arp::RTUNITINFO::SECTID},
        {"LAYERTYPE", &arp::RTUNITINFO::LAYERTYPE},
        {"UNITLOGICID", &arp::RTUNITINFO::UNITLOGICID},
        {"GETWAVEWAY", &arp::RTUNITINFO::GETWAVEWAY},
        {"CRCLCK", &arp::RTUNITINFO::CRCLCK},
        {"CRCIDX", &arp::RTUNITINFO::CRCIDX},
        {"CFGCHECKRESULT", &arp::RTUNITINFO::CFGCHECKRESULT},
        {"PARALLELCONTROLSET", &arp::RTUNITINFO::PARALLELCONTROLSET},
        {"PARALLELCONTROLNUM", &arp::RTUNITINFO::PARALLELCONTROLNUM},
        {"PARALLELSETNUM", &arp::RTUNITINFO::PARALLELSETNUM}
    };
    spec.texts = {
        {"UNITNAME", &arp::RTUNITINFO::UNITNAME},
        {"IPA", &arp::RTUNITINFO::IPA},
        {"IPB", &arp::RTUNITINFO::IPB},
        {"RES", &arp::RTUNITINFO::RES},
        {"STRFILTERYX", &arp::RTUNITINFO::STRFILTERYX},
        {"IPC", &arp::RTUNITINFO::IPC},
        {"WAVEDIR", &arp::RTUNITINFO::WAVEDIR},
        {"UNITLOGICNAME", &arp::RTUNITINFO::UNITLOGICNAME},
        {"UNITMAINORSLAVESIGNALINFO", &arp::RTUNITINFO::UNITMAINORSLAVESIGNALINFO},
        {"IEDNAME", &arp::RTUNITINFO::IEDNAME},
        {"RESINFO", &arp::RTUNITINFO::RESINFO}
    };
    spec.times = {
        {"ONLINESTARTTIME", &arp::RTUNITINFO::ONLINESTARTTIME}
    };
    spec.blobs = {
        {"YCYXCHANNELLINKEDINFO", &arp::RTUNITINFO::YCYXCHANNELLINKEDINFO}
    };
    return spec;
}

// 表 RTANALOG，主键 YCSIGNALID。
TableSpec<arp::RTANALOG> rtAnalogSpec() {
    TableSpec<arp::RTANALOG> spec;
    spec.tableName = "RTANALOG";
    spec.keyName = "YCSIGNALID";
    spec.ints = {
        {"YCSIGNALID", &arp::RTANALOG::YCSIGNALID},
        {"SITEID", &arp::RTANALOG::SITEID},
        {"BAYID", &arp::RTANALOG::BAYID},
        {"EQUIPID", &arp::RTANALOG::EQUIPID},
        {"PROPERTY", &arp::RTANALOG::PROPERTY},
        {"SIGNALGRADE", &arp::RTANALOG::SIGNALGRADE},
        {"TYPE", &arp::RTANALOG::TYPE},
        {"NODEALIAID", &arp::RTANALOG::NODEALIAID},
        {"UNITID", &arp::RTANALOG::UNITID},
        {"UNITMODELID", &arp::RTANALOG::UNITMODELID},
        {"POINTID", &arp::RTANALOG::POINTID},
        {"ALARMAVAILBLE", &arp::RTANALOG::ALARMAVAILBLE},
        {"ALARMGRADE", &arp::RTANALOG::ALARMGRADE},
        {"ALARMPICID", &arp::RTANALOG::ALARMPICID},
        {"ALARMFLASHFLAG", &arp::RTANALOG::ALARMFLASHFLAG},
        {"SIGUNITNAMEID", &arp::RTANALOG::SIGUNITNAMEID},
        {"CALCID", &arp::RTANALOG::CALCID},
        {"STOREMODE", &arp::RTANALOG::STOREMODE},
        {"STOREPERIOD", &arp::RTANALOG::STOREPERIOD},
        {"SEQINNODE", &arp::RTANALOG::SEQINNODE},
        {"STATUS", &arp::RTANALOG::STATUS},
        {"BREAKLIMIT", &arp::RTANALOG::BREAKLIMIT},
        {"ABNORMALTIMES", &arp::RTANALOG::ABNORMALTIMES},
        {"LINKCTRLID", &arp::RTANALOG::LINKCTRLID},
        {"ALARMDELAYTIMER", &arp::RTANALOG::ALARMDELAYTIMER},
        {"CHANGELESSONFLAG", &arp::RTANALOG::CHANGELESSONFLAG},
        {"UNITLOGICID", &arp::RTANALOG::UNITLOGICID},
        {"FUN", &arp::RTANALOG::FUN},
        {"INF", &arp::RTANALOG::INF},
        {"CPUADR", &arp::RTANALOG::CPUADR},
        {"LINKYSID", &arp::RTANALOG::LINKYSID}
    };
    spec.reals = {
        {"ALARMTOP", &arp::RTANALOG::ALARMTOP},
        {"ALARMTOPDEATH", &arp::RTANALOG::ALARMTOPDEATH},
        {"ALARMBOTTOM", &arp::RTANALOG::ALARMBOTTOM},
        {"ALARMBOTTOMDEATH", &arp::RTANALOG::ALARMBOTTOMDEATH},
        {"ALARMHITOP", &arp::RTANALOG::ALARMHITOP},
        {"ALARMHITOPDEATH", &arp::RTANALOG::ALARMHITOPDEATH},
        {"ALARMLOWBOTTOM", &arp::RTANALOG::ALARMLOWBOTTOM},
        {"ALARMLOWBOTTOMDEATH", &arp::RTANALOG::ALARMLOWBOTTOMDEATH},
        {"ALARMCHANGEVALUE", &arp::RTANALOG::ALARMCHANGEVALUE},
        {"PTORCT", &arp::RTANALOG::PTORCT},
        {"TIMESPARA", &arp::RTANALOG::TIMESPARA},
        {"ADDPARA", &arp::RTANALOG::ADDPARA},
        {"SENSITY", &arp::RTANALOG::SENSITY},
        {"VALUEOLD", &arp::RTANALOG::VALUEOLD},
        {"REALVALUE", &arp::RTANALOG::REALVALUE},
        {"DVALUE", &arp::RTANALOG::DVALUE},
        {"SCALE", &arp::RTANALOG::SCALE},
        {"SCOPE", &arp::RTANALOG::SCOPE},
        {"YCMAXVALUE", &arp::RTANALOG::YCMAXVALUE},
        {"LOWVOLTRATING", &arp::RTANALOG::LOWVOLTRATING}
    };
    spec.texts = {
        {"YCSIGNALNAME", &arp::RTANALOG::YCSIGNALNAME},
        {"YCPROPERTYNAME", &arp::RTANALOG::YCPROPERTYNAME},
        {"MMSVARNAME", &arp::RTANALOG::MMSVARNAME},
        {"YCSN", &arp::RTANALOG::YCSN},
        {"SHORTADDR61850", &arp::RTANALOG::SHORTADDR61850}
    };
    spec.times = {
        {"CURRENTTIMETAG", &arp::RTANALOG::CURRENTTIMETAG}
    };
    return spec;
}

// 表 RTDIGITAL，主键 YXSIGNALID。
TableSpec<arp::RTDIGITAL> rtDigitalSpec() {
    TableSpec<arp::RTDIGITAL> spec;
    spec.tableName = "RTDIGITAL";
    spec.keyName = "YXSIGNALID";
    spec.ints = {
        {"YXSIGNALID", &arp::RTDIGITAL::YXSIGNALID},
        {"SITEID", &arp::RTDIGITAL::SITEID},
        {"BAYID", &arp::RTDIGITAL::BAYID},
        {"EQUIPID", &arp::RTDIGITAL::EQUIPID},
        {"PROPERTY", &arp::RTDIGITAL::PROPERTY},
        {"TYPE", &arp::RTDIGITAL::TYPE},
        {"NODEALIAID", &arp::RTDIGITAL::NODEALIAID},
        {"UNITID", &arp::RTDIGITAL::UNITID},
        {"UNITMODELID", &arp::RTDIGITAL::UNITMODELID},
        {"POINTTYPE", &arp::RTDIGITAL::POINTTYPE},
        {"POINTID", &arp::RTDIGITAL::POINTID},
        {"CLOSEPOINTID", &arp::RTDIGITAL::CLOSEPOINTID},
        {"OPENPOINTID", &arp::RTDIGITAL::OPENPOINTID},
        {"CTRLBYTE", &arp::RTDIGITAL::CTRLBYTE},
        {"ALARMFLAGOPEN", &arp::RTDIGITAL::ALARMFLAGOPEN},
        {"ALARMFLAGCLOSE", &arp::RTDIGITAL::ALARMFLAGCLOSE},
        {"ALARMOPENPICID", &arp::RTDIGITAL::ALARMOPENPICID},
        {"ALARMCLOSEPICID", &arp::RTDIGITAL::ALARMCLOSEPICID},
        {"LINKCTRLID", &arp::RTDIGITAL::LINKCTRLID},
        {"CALCID", &arp::RTDIGITAL::CALCID},
        {"SEQINNODE", &arp::RTDIGITAL::SEQINNODE},
        {"CLOSESEQINNODE", &arp::RTDIGITAL::CLOSESEQINNODE},
        {"OPENSEQINNODE", &arp::RTDIGITAL::OPENSEQINNODE},
        {"VALUEOLD", &arp::RTDIGITAL::VALUEOLD},
        {"REALVALUE", &arp::RTDIGITAL::REALVALUE},
        {"DVALUE", &arp::RTDIGITAL::DVALUE},
        {"STATUS", &arp::RTDIGITAL::STATUS},
        {"ABNORMALTIMES", &arp::RTDIGITAL::ABNORMALTIMES},
        {"ALWAYSONOFF", &arp::RTDIGITAL::ALWAYSONOFF},
        {"OPENALWAYSONOFF", &arp::RTDIGITAL::OPENALWAYSONOFF},
        {"CLOSEALWAYSONOFF", &arp::RTDIGITAL::CLOSEALWAYSONOFF},
        {"FILTERCOS", &arp::RTDIGITAL::FILTERCOS},
        {"FILTERSOE", &arp::RTDIGITAL::FILTERSOE},
        {"REALARMFLAG", &arp::RTDIGITAL::REALARMFLAG},
        {"SMSSENDFLAG", &arp::RTDIGITAL::SMSSENDFLAG},
        {"KEEPFROMCLOSETOOTHER", &arp::RTDIGITAL::KEEPFROMCLOSETOOTHER},
        {"KEEPFROMOPENTOOTHER", &arp::RTDIGITAL::KEEPFROMOPENTOOTHER},
        {"SETVALUE", &arp::RTDIGITAL::SETVALUE},
        {"WFSTATUS", &arp::RTDIGITAL::WFSTATUS},
        {"ALARMSIGNALTYPE", &arp::RTDIGITAL::ALARMSIGNALTYPE},
        {"ALARMDELAYTIMER", &arp::RTDIGITAL::ALARMDELAYTIMER},
        {"ALARMTRIGGER", &arp::RTDIGITAL::ALARMTRIGGER},
        {"NOFILTERSETTINGCOUNT", &arp::RTDIGITAL::NOFILTERSETTINGCOUNT},
        {"COUNTSHOWLINKYCID", &arp::RTDIGITAL::COUNTSHOWLINKYCID},
        {"DELAYALARMONFLAG", &arp::RTDIGITAL::DELAYALARMONFLAG},
        {"FILTERALARMONFLAG", &arp::RTDIGITAL::FILTERALARMONFLAG},
        {"RELATIONFAULTYX", &arp::RTDIGITAL::RELATIONFAULTYX},
        {"SPECCOMPSIGID", &arp::RTDIGITAL::SPECCOMPSIGID},
        {"UNITLOGICID", &arp::RTDIGITAL::UNITLOGICID},
        {"FUN", &arp::RTDIGITAL::FUN},
        {"INF", &arp::RTDIGITAL::INF},
        {"CLOSEFUN", &arp::RTDIGITAL::CLOSEFUN},
        {"CLOSEINF", &arp::RTDIGITAL::CLOSEINF},
        {"OPENFUN", &arp::RTDIGITAL::OPENFUN},
        {"OPENINF", &arp::RTDIGITAL::OPENINF},
        {"CPUADR", &arp::RTDIGITAL::CPUADR},
        {"CLOSECPUADR", &arp::RTDIGITAL::CLOSECPUADR},
        {"OPENCPUADR", &arp::RTDIGITAL::OPENCPUADR}
    };
    spec.texts = {
        {"YXSIGNALNAME", &arp::RTDIGITAL::YXSIGNALNAME},
        {"ALARMOPENMSG", &arp::RTDIGITAL::ALARMOPENMSG},
        {"ALARMCLOSEMSG", &arp::RTDIGITAL::ALARMCLOSEMSG},
        {"ALARMCLOSECLOSEMSG", &arp::RTDIGITAL::ALARMCLOSECLOSEMSG},
        {"ALARMOPENOPENMSG", &arp::RTDIGITAL::ALARMOPENOPENMSG},
        {"MMSVARNAME", &arp::RTDIGITAL::MMSVARNAME},
        {"SHORTADDR61850", &arp::RTDIGITAL::SHORTADDR61850}
    };
    spec.times = {
        {"CURRENTTIMETAG", &arp::RTDIGITAL::CURRENTTIMETAG}
    };
    return spec;
}

// 表 RTCONTROL，主键 CTRLSIGNALID。
TableSpec<arp::RTCONTROL> rtControlSpec() {
    TableSpec<arp::RTCONTROL> spec;
    spec.tableName = "RTCONTROL";
    spec.keyName = "CTRLSIGNALID";
    spec.ints = {
        {"CTRLSIGNALID", &arp::RTCONTROL::CTRLSIGNALID},
        {"SITEID", &arp::RTCONTROL::SITEID},
        {"BAYID", &arp::RTCONTROL::BAYID},
        {"EQUIPID", &arp::RTCONTROL::EQUIPID},
        {"NODEALIAID", &arp::RTCONTROL::NODEALIAID},
        {"UNITID", &arp::RTCONTROL::UNITID},
        {"UNITMODELID", &arp::RTCONTROL::UNITMODELID},
        {"CLOSEPOINTID", &arp::RTCONTROL::CLOSEPOINTID},
        {"TRIPPOINTID", &arp::RTCONTROL::TRIPPOINTID},
        {"STOPPOINTID", &arp::RTCONTROL::STOPPOINTID},
        {"CONTROLTYPE", &arp::RTCONTROL::CONTROLTYPE},
        {"OPERTYPE", &arp::RTCONTROL::OPERTYPE},
        {"CONDITIONEXPID", &arp::RTCONTROL::CONDITIONEXPID},
        {"CLOSESEQINNODE", &arp::RTCONTROL::CLOSESEQINNODE},
        {"TRIPSEQINNODE", &arp::RTCONTROL::TRIPSEQINNODE},
        {"STOPSEQINNODE", &arp::RTCONTROL::STOPSEQINNODE},
        {"NEEDCHECKSTATE", &arp::RTCONTROL::NEEDCHECKSTATE},
        {"NEEDWFCHECK", &arp::RTCONTROL::NEEDWFCHECK},
        {"YKALLOWSTOP", &arp::RTCONTROL::YKALLOWSTOP},
        {"WFINVALIDYK", &arp::RTCONTROL::WFINVALIDYK},
        {"CHANNELTYPE", &arp::RTCONTROL::CHANNELTYPE},
        {"UNITLOGICID", &arp::RTCONTROL::UNITLOGICID},
        {"CLOSEFUN", &arp::RTCONTROL::CLOSEFUN},
        {"CLOSEINF", &arp::RTCONTROL::CLOSEINF},
        {"TRIPFUN", &arp::RTCONTROL::TRIPFUN},
        {"TRIPINF", &arp::RTCONTROL::TRIPINF},
        {"STOPFUN", &arp::RTCONTROL::STOPFUN},
        {"STOPINF", &arp::RTCONTROL::STOPINF},
        {"CLOSECPUADR", &arp::RTCONTROL::CLOSECPUADR},
        {"TRIPCPUADR", &arp::RTCONTROL::TRIPCPUADR},
        {"STOPCPUADR", &arp::RTCONTROL::STOPCPUADR},
        {"CLOSERULEID", &arp::RTCONTROL::CLOSERULEID},
        {"TRIPRULEID", &arp::RTCONTROL::TRIPRULEID}
    };
    spec.reals = {
        {"SETTINGVALUE", &arp::RTCONTROL::SETTINGVALUE}
    };
    spec.texts = {
        {"CTRLSIGNALNAME", &arp::RTCONTROL::CTRLSIGNALNAME},
        {"CLOSEDESCRIPTION", &arp::RTCONTROL::CLOSEDESCRIPTION},
        {"TRIPDESCRIPTION", &arp::RTCONTROL::TRIPDESCRIPTION},
        {"MMSVARNAME", &arp::RTCONTROL::MMSVARNAME},
        {"SHORTADDR61850", &arp::RTCONTROL::SHORTADDR61850},
        {"YTSTOPMMSVARNAME", &arp::RTCONTROL::YTSTOPMMSVARNAME}
    };
    return spec;
}

// 表 RTPOWER，主键 YMSIGNALID。
TableSpec<arp::RTPOWER> rtPowerSpec() {
    TableSpec<arp::RTPOWER> spec;
    spec.tableName = "RTPOWER";
    spec.keyName = "YMSIGNALID";
    spec.ints = {
        {"YMSIGNALID", &arp::RTPOWER::YMSIGNALID},
        {"SITEID", &arp::RTPOWER::SITEID},
        {"BAYID", &arp::RTPOWER::BAYID},
        {"EQUIPID", &arp::RTPOWER::EQUIPID},
        {"NODEALIAID", &arp::RTPOWER::NODEALIAID},
        {"UNITID", &arp::RTPOWER::UNITID},
        {"UNITMODELID", &arp::RTPOWER::UNITMODELID},
        {"POINTID", &arp::RTPOWER::POINTID},
        {"PROPERTY", &arp::RTPOWER::PROPERTY},
        {"TYPE", &arp::RTPOWER::TYPE},
        {"SIGUNITNAMEID", &arp::RTPOWER::SIGUNITNAMEID},
        {"CALCID", &arp::RTPOWER::CALCID},
        {"STOREMODE", &arp::RTPOWER::STOREMODE},
        {"STOREPERIOD", &arp::RTPOWER::STOREPERIOD},
        {"SEQINNODE", &arp::RTPOWER::SEQINNODE},
        {"STATUS", &arp::RTPOWER::STATUS},
        {"UNITLOGICID", &arp::RTPOWER::UNITLOGICID}
    };
    spec.reals = {
        {"INITVALUE", &arp::RTPOWER::INITVALUE},
        {"MAXVALUE", &arp::RTPOWER::MAXVALUE},
        {"PTORCT", &arp::RTPOWER::PTORCT},
        {"TIMESPARA", &arp::RTPOWER::TIMESPARA},
        {"ADDPARA", &arp::RTPOWER::ADDPARA},
        {"SENSITY", &arp::RTPOWER::SENSITY},
        {"VALUEOLD", &arp::RTPOWER::VALUEOLD},
        {"REALVALUE", &arp::RTPOWER::REALVALUE},
        {"DVALUE", &arp::RTPOWER::DVALUE},
        {"CUMULATEVALUE", &arp::RTPOWER::CUMULATEVALUE},
        {"SCALE", &arp::RTPOWER::SCALE}
    };
    spec.texts = {
        {"YMSIGNALNAME", &arp::RTPOWER::YMSIGNALNAME},
        {"MMSVARNAME", &arp::RTPOWER::MMSVARNAME},
        {"SHORTADDR61850", &arp::RTPOWER::SHORTADDR61850}
    };
    spec.times = {
        {"CURRENTTIMETAG", &arp::RTPOWER::CURRENTTIMETAG}
    };
    return spec;
}

// 表 ARPSET，主键 YSSIGNALID。遥设点：通道（CHANNELTYPE）、装置、节点内序号和点号与遥控同一套。
TableSpec<arp::ARPSET> arpSetSpec() {
    TableSpec<arp::ARPSET> spec;
    spec.tableName = "ARPSET";
    spec.keyName = "YSSIGNALID";
    spec.ints = {
        {"YSSIGNALID", &arp::ARPSET::YSSIGNALID},
        {"SITEID", &arp::ARPSET::SITEID},
        {"BAYID", &arp::ARPSET::BAYID},
        {"EQUIPID", &arp::ARPSET::EQUIPID},
        {"CHANNELTYPE", &arp::ARPSET::CHANNELTYPE},
        {"NODEALIAID", &arp::ARPSET::NODEALIAID},
        {"UNITLOGICID", &arp::ARPSET::UNITLOGICID},
        {"UNITID", &arp::ARPSET::UNITID},
        {"UNITMODELID", &arp::ARPSET::UNITMODELID},
        {"CPUADR", &arp::ARPSET::CPUADR},
        {"SEQINNODE", &arp::ARPSET::SEQINNODE},
        {"POINTID", &arp::ARPSET::POINTID},
        {"NEEDCHECKVALUE", &arp::ARPSET::NEEDCHECKVALUE}
    };
    spec.texts = {
        {"YSSIGNALNAME", &arp::ARPSET::YSSIGNALNAME},
        {"MMSVARNAME", &arp::ARPSET::MMSVARNAME},
        {"SHORTADDR61850", &arp::ARPSET::SHORTADDR61850}
    };
    return spec;
}

// 表 CFGSECTION，主键 SECTID。
TableSpec<arp::acquire::CFGSECTION> cfgSectionSpec() {
    TableSpec<arp::acquire::CFGSECTION> spec;
    spec.tableName = "CFGSECTION";
    spec.keyName = "SECTID";
    spec.ints = {
        {"SECTID", &arp::acquire::CFGSECTION::SECTID},
        {"SECTALIAID", &arp::acquire::CFGSECTION::SECTALIAID},
        {"SECTMODELID", &arp::acquire::CFGSECTION::SECTMODELID},
        {"SITEID", &arp::acquire::CFGSECTION::SITEID},
        {"NODEALIAID", &arp::acquire::CFGSECTION::NODEALIAID},
        {"SEQINNODE", &arp::acquire::CFGSECTION::SEQINNODE},
        {"SECTTYPE", &arp::acquire::CFGSECTION::SECTTYPE},
        {"SECTPARA", &arp::acquire::CFGSECTION::SECTPARA}
    };
    spec.texts = {
        {"SECTNAME", &arp::acquire::CFGSECTION::SECTNAME},
        {"SECTALIANAME", &arp::acquire::CFGSECTION::SECTALIANAME},
        {"STRIPA1", &arp::acquire::CFGSECTION::STRIPA1},
        {"STRIPA2", &arp::acquire::CFGSECTION::STRIPA2},
        {"STRIPA3", &arp::acquire::CFGSECTION::STRIPA3},
        {"STRIPA4", &arp::acquire::CFGSECTION::STRIPA4},
        {"STRIPB1", &arp::acquire::CFGSECTION::STRIPB1},
        {"STRIPB2", &arp::acquire::CFGSECTION::STRIPB2},
        {"STRIPB3", &arp::acquire::CFGSECTION::STRIPB3},
        {"STRIPB4", &arp::acquire::CFGSECTION::STRIPB4},
        {"STRIPINF", &arp::acquire::CFGSECTION::STRIPINF}
    };
    return spec;
}

// 表 CFGCOMMPORT，主键 PORTID。
TableSpec<arp::acquire::CFGCOMMPORT> cfgCommPortSpec() {
    TableSpec<arp::acquire::CFGCOMMPORT> spec;
    spec.tableName = "CFGCOMMPORT";
    spec.keyName = "PORTID";
    spec.ints = {
        {"PORTID", &arp::acquire::CFGCOMMPORT::PORTID},
        {"PORTLOGICID", &arp::acquire::CFGCOMMPORT::PORTLOGICID},
        {"IFOPENED", &arp::acquire::CFGCOMMPORT::IFOPENED},
        {"PORTUSAGE", &arp::acquire::CFGCOMMPORT::PORTUSAGE},
        {"NODEALIAID", &arp::acquire::CFGCOMMPORT::NODEALIAID},
        {"SITEID", &arp::acquire::CFGCOMMPORT::SITEID},
        {"PORTINSECTID", &arp::acquire::CFGCOMMPORT::PORTINSECTID},
        {"SLAVEPORTINSECTID", &arp::acquire::CFGCOMMPORT::SLAVEPORTINSECTID},
        {"MAINSLAVE", &arp::acquire::CFGCOMMPORT::MAINSLAVE},
        {"PORTTYPE", &arp::acquire::CFGCOMMPORT::PORTTYPE},
        {"PORTPROTOCOLID", &arp::acquire::CFGCOMMPORT::PORTPROTOCOLID},
        {"PARAASYNMODE", &arp::acquire::CFGCOMMPORT::PARAASYNMODE},
        {"PARAASYNBAUD", &arp::acquire::CFGCOMMPORT::PARAASYNBAUD},
        {"PARAASYNDATABIT", &arp::acquire::CFGCOMMPORT::PARAASYNDATABIT},
        {"PARAASYNSTOPBIT", &arp::acquire::CFGCOMMPORT::PARAASYNSTOPBIT},
        {"PARAASYNCHECKBIT", &arp::acquire::CFGCOMMPORT::PARAASYNCHECKBIT},
        {"PARANETPORT", &arp::acquire::CFGCOMMPORT::PARANETPORT},
        {"PARANETSPEED", &arp::acquire::CFGCOMMPORT::PARANETSPEED},
        {"PARANETRUNMODE", &arp::acquire::CFGCOMMPORT::PARANETRUNMODE},
        {"PARACANMODE", &arp::acquire::CFGCOMMPORT::PARACANMODE},
        {"PARACANSPEED", &arp::acquire::CFGCOMMPORT::PARACANSPEED},
        {"SECTID", &arp::acquire::CFGCOMMPORT::SECTID},
        {"BOUNDNET", &arp::acquire::CFGCOMMPORT::BOUNDNET},
        {"IFUSEFLOATIP", &arp::acquire::CFGCOMMPORT::IFUSEFLOATIP},
        {"POLLINGINTV", &arp::acquire::CFGCOMMPORT::POLLINGINTV},
        {"IDLEINTV", &arp::acquire::CFGCOMMPORT::IDLEINTV}
    };
    spec.texts = {
        {"PORTNAME", &arp::acquire::CFGCOMMPORT::PORTNAME},
        {"PORTALIANAMEQ", &arp::acquire::CFGCOMMPORT::PORTALIANAMEQ},
        {"PARANETADDR", &arp::acquire::CFGCOMMPORT::PARANETADDR},
        {"PARANETMASK", &arp::acquire::CFGCOMMPORT::PARANETMASK},
        {"PARANETGATE", &arp::acquire::CFGCOMMPORT::PARANETGATE},
        {"PARANETADDRB", &arp::acquire::CFGCOMMPORT::PARANETADDRB},
        {"RES", &arp::acquire::CFGCOMMPORT::RES},
        {"PORTDESCRIPTION", &arp::acquire::CFGCOMMPORT::PORTDESCRIPTION},
        {"RESINFO", &arp::acquire::CFGCOMMPORT::RESINFO}
    };
    return spec;
}

// 表 HTDAYSTORE，主键 ID。
TableSpec<arp::acquire::HTDAYSTORE> htDayStoreSpec() {
    TableSpec<arp::acquire::HTDAYSTORE> spec;
    spec.tableName = "HTDAYSTORE";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::acquire::HTDAYSTORE::ID},
        {"SIGTYPE", &arp::acquire::HTDAYSTORE::SIGTYPE},
        {"SIGID", &arp::acquire::HTDAYSTORE::SIGID},
        {"STOREMODE", &arp::acquire::HTDAYSTORE::STOREMODE},
        {"STOREPERIOD", &arp::acquire::HTDAYSTORE::STOREPERIOD}
    };
    spec.texts = {
        {"SIGNAME", &arp::acquire::HTDAYSTORE::SIGNAME},
        {"SITENAME", &arp::acquire::HTDAYSTORE::SITENAME},
        {"BAYNAME", &arp::acquire::HTDAYSTORE::BAYNAME},
        {"EQUIPNAME", &arp::acquire::HTDAYSTORE::EQUIPNAME}
    };
    return spec;
}

// 表 SYSINFOTABLE，主键 ID。
TableSpec<arp::SYSINFOTABLE> sysInfoSpec() {
    TableSpec<arp::SYSINFOTABLE> spec;
    spec.tableName = "SYSINFOTABLE";
    spec.keyName = "ID";
    spec.ints = {
        {"SERVERMODE", &arp::SYSINFOTABLE::SERVERMODE},
        {"FRONTERMODE", &arp::SYSINFOTABLE::FRONTERMODE},
        {"NETMODE", &arp::SYSINFOTABLE::NETMODE},
        {"REMOTELOCALYXID", &arp::SYSINFOTABLE::REMOTELOCALYXID},
        {"REMOTELOCALLOCK", &arp::SYSINFOTABLE::REMOTELOCALLOCK},
        {"WFLOCKYXID", &arp::SYSINFOTABLE::WFLOCKYXID},
        {"WFLOCK", &arp::SYSINFOTABLE::WFLOCK},
        {"NORMALDAYS", &arp::SYSINFOTABLE::NORMALDAYS},
        {"FREQUENCEID", &arp::SYSINFOTABLE::FREQUENCEID},
        {"EVENTSIGNALID", &arp::SYSINFOTABLE::EVENTSIGNALID},
        {"CFGVERSION", &arp::SYSINFOTABLE::CFGVERSION},
        {"CHECKTIMEALIAFRONTER", &arp::SYSINFOTABLE::CHECKTIMEALIAFRONTER},
        {"ANETYXID", &arp::SYSINFOTABLE::ANETYXID},
        {"BNETYXID", &arp::SYSINFOTABLE::BNETYXID},
        {"CONTROLSTATE", &arp::SYSINFOTABLE::CONTROLSTATE},
        {"GOONYT", &arp::SYSINFOTABLE::GOONYT},
        {"SOECOSDELAY", &arp::SYSINFOTABLE::SOECOSDELAY},
        {"AUTOACKCOSNUM", &arp::SYSINFOTABLE::AUTOACKCOSNUM},
        {"AUTOACKCOSTIME", &arp::SYSINFOTABLE::AUTOACKCOSTIME},
        {"AUTOACKSOENUM", &arp::SYSINFOTABLE::AUTOACKSOENUM},
        {"AUTOACKSOETIME", &arp::SYSINFOTABLE::AUTOACKSOETIME},
        {"AUTOACKRLYEVENTNUM", &arp::SYSINFOTABLE::AUTOACKRLYEVENTNUM},
        {"AUTOACKRLYEVENTTIME", &arp::SYSINFOTABLE::AUTOACKRLYEVENTTIME},
        {"AUTOACKOVERLIMITNUM", &arp::SYSINFOTABLE::AUTOACKOVERLIMITNUM},
        {"AUTOACKOVERLIMITTIME", &arp::SYSINFOTABLE::AUTOACKOVERLIMITTIME},
        {"AUTOACKSELFCHECKNUM", &arp::SYSINFOTABLE::AUTOACKSELFCHECKNUM},
        {"AUTOACKSELFCHECKTIME", &arp::SYSINFOTABLE::AUTOACKSELFCHECKTIME},
        {"AUTOACKSYSTEMERRORNUM", &arp::SYSINFOTABLE::AUTOACKSYSTEMERRORNUM},
        {"AUTOACKSYSTEMERRORTIME", &arp::SYSINFOTABLE::AUTOACKSYSTEMERRORTIME},
        {"AUTOACKVQCNUM", &arp::SYSINFOTABLE::AUTOACKVQCNUM},
        {"AUTOACKVQCTIME", &arp::SYSINFOTABLE::AUTOACKVQCTIME},
        {"AUTOACKOPERATIONNUM", &arp::SYSINFOTABLE::AUTOACKOPERATIONNUM},
        {"STATIONZF", &arp::SYSINFOTABLE::STATIONZF},
        {"MAINUNITDATAVER", &arp::SYSINFOTABLE::MAINUNITDATAVER},
        {"YCIDPANEL1", &arp::SYSINFOTABLE::YCIDPANEL1},
        {"YCIDPANEL2", &arp::SYSINFOTABLE::YCIDPANEL2},
        {"WFTYPE", &arp::SYSINFOTABLE::WFTYPE},
        {"WFCOMMNO", &arp::SYSINFOTABLE::WFCOMMNO},
        {"WFBAUDRATE", &arp::SYSINFOTABLE::WFBAUDRATE},
        {"WFDATABIT", &arp::SYSINFOTABLE::WFDATABIT},
        {"WFSTOPBIT", &arp::SYSINFOTABLE::WFSTOPBIT},
        {"WFPARITYBIT", &arp::SYSINFOTABLE::WFPARITYBIT},
        {"YKMON", &arp::SYSINFOTABLE::YKMON},
        {"YTMON", &arp::SYSINFOTABLE::YTMON},
        {"RLYSETMON", &arp::SYSINFOTABLE::RLYSETMON},
        {"RLYRESETMON", &arp::SYSINFOTABLE::RLYRESETMON},
        {"DBCFGMON", &arp::SYSINFOTABLE::DBCFGMON},
        {"VQCON", &arp::SYSINFOTABLE::VQCON},
        {"VQCDEBUG", &arp::SYSINFOTABLE::VQCDEBUG},
        {"OPERTIMEOUT", &arp::SYSINFOTABLE::OPERTIMEOUT},
        {"RELAYINFOUSECNET", &arp::SYSINFOTABLE::RELAYINFOUSECNET},
        {"RUNWFORDERBYBAY", &arp::SYSINFOTABLE::RUNWFORDERBYBAY},
        {"BAYWFAUTORUNDELAY", &arp::SYSINFOTABLE::BAYWFAUTORUNDELAY},
        {"PROTOCOLTYPE", &arp::SYSINFOTABLE::PROTOCOLTYPE},
        {"PTCZFBNO", &arp::SYSINFOTABLE::PTCZFBNO},
        {"PTCCOMMNO", &arp::SYSINFOTABLE::PTCCOMMNO},
        {"PTCDATABITS", &arp::SYSINFOTABLE::PTCDATABITS},
        {"PTCBAUD", &arp::SYSINFOTABLE::PTCBAUD},
        {"PTCSTOPBITS", &arp::SYSINFOTABLE::PTCSTOPBITS},
        {"PTCPARITY", &arp::SYSINFOTABLE::PTCPARITY},
        {"CVTHIGHTV", &arp::SYSINFOTABLE::CVTHIGHTV},
        {"CVTLOWV", &arp::SYSINFOTABLE::CVTLOWV},
        {"SYNREGULATECFG", &arp::SYSINFOTABLE::SYNREGULATECFG},
        {"ALALMAGAINDELAYTIME", &arp::SYSINFOTABLE::ALALMAGAINDELAYTIME},
        {"CLEARDRAWOBJANDALARMVOICE", &arp::SYSINFOTABLE::CLEARDRAWOBJANDALARMVOICE},
        {"ALALMTABLESET", &arp::SYSINFOTABLE::ALALMTABLESET},
        {"ACKALARMNEEDUSERCHECK", &arp::SYSINFOTABLE::ACKALARMNEEDUSERCHECK},
        {"WAVEUSENETDISK", &arp::SYSINFOTABLE::WAVEUSENETDISK},
        {"COUNTSTATISTICSCALE", &arp::SYSINFOTABLE::COUNTSTATISTICSCALE},
        {"COUNTSTATISTICDAYSTARTTIME", &arp::SYSINFOTABLE::COUNTSTATISTICDAYSTARTTIME},
        {"CLASSIFICATIONONFLAG", &arp::SYSINFOTABLE::CLASSIFICATIONONFLAG},
        {"SOECLASSIFICATIONON", &arp::SYSINFOTABLE::SOECLASSIFICATIONON},
        {"COSCLASSIFICATIONON", &arp::SYSINFOTABLE::COSCLASSIFICATIONON},
        {"OVERLIMITCLASSIFICATIONON", &arp::SYSINFOTABLE::OVERLIMITCLASSIFICATIONON},
        {"FAULTSOECOSCHANGEON", &arp::SYSINFOTABLE::FAULTSOECOSCHANGEON},
        {"ADJCOMBAUD", &arp::SYSINFOTABLE::ADJCOMBAUD},
        {"ADJCOMCHECKBIT", &arp::SYSINFOTABLE::ADJCOMCHECKBIT},
        {"ADJCOMDATABIT", &arp::SYSINFOTABLE::ADJCOMDATABIT},
        {"ADJCOMCOMNO", &arp::SYSINFOTABLE::ADJCOMCOMNO},
        {"ADJCOMSTOPBIT", &arp::SYSINFOTABLE::ADJCOMSTOPBIT},
        {"CHECKCHANGELESS", &arp::SYSINFOTABLE::CHECKCHANGELESS},
        {"MAINUNITTYPEINFOFILEDOWNITEMS", &arp::SYSINFOTABLE::MAINUNITTYPEINFOFILEDOWNITEMS},
        {"FRONTERVER", &arp::SYSINFOTABLE::FRONTERVER},
        {"DUALCTRLID", &arp::SYSINFOTABLE::DUALCTRLID},
        {"TIMEOFFAULTYXCOSKEEPALIVE", &arp::SYSINFOTABLE::TIMEOFFAULTYXCOSKEEPALIVE},
        {"RULECHECKYXID", &arp::SYSINFOTABLE::RULECHECKYXID},
        {"YTYKOPERPERSONCHECK", &arp::SYSINFOTABLE::YTYKOPERPERSONCHECK},
        {"YTYKMONPERSONCHECK", &arp::SYSINFOTABLE::YTYKMONPERSONCHECK},
        {"FORCEOPENORCLOSECHECK", &arp::SYSINFOTABLE::FORCEOPENORCLOSECHECK},
        {"HISTORYDATASTOREYEAR", &arp::SYSINFOTABLE::HISTORYDATASTOREYEAR},
        {"ID", &arp::SYSINFOTABLE::ID},
        {"VERSION", &arp::SYSINFOTABLE::VERSION},
        {"ISCVTEXIST", &arp::SYSINFOTABLE::ISCVTEXIST},
        {"ISWFEXIST", &arp::SYSINFOTABLE::ISWFEXIST},
        {"YKOPERCHECK", &arp::SYSINFOTABLE::YKOPERCHECK},
        {"YTOPERCHECK", &arp::SYSINFOTABLE::YTOPERCHECK},
        {"YSOPERCHECK", &arp::SYSINFOTABLE::YSOPERCHECK},
        {"RLYSETOPERCHECK", &arp::SYSINFOTABLE::RLYSETOPERCHECK},
        {"RLYRESETOPERCHECK", &arp::SYSINFOTABLE::RLYRESETOPERCHECK},
        {"YSMON", &arp::SYSINFOTABLE::YSMON},
        {"AGVCON", &arp::SYSINFOTABLE::AGVCON}
    };
    spec.texts = {
        {"DEFAULTMAINSERVER", &arp::SYSINFOTABLE::DEFAULTMAINSERVER},
        {"VALLEY", &arp::SYSINFOTABLE::VALLEY},
        {"PEAK", &arp::SYSINFOTABLE::PEAK},
        {"PROJECTNAME", &arp::SYSINFOTABLE::PROJECTNAME},
        {"FAULTREMCFG", &arp::SYSINFOTABLE::FAULTREMCFG},
        {"NETDISKIP", &arp::SYSINFOTABLE::NETDISKIP},
        {"WAVENETDISKROOTDIR", &arp::SYSINFOTABLE::WAVENETDISKROOTDIR}
    };
    spec.times = {
        {"UPDATETIME", &arp::SYSINFOTABLE::UPDATETIME},
        {"SAFETIMESTART", &arp::SYSINFOTABLE::SAFETIMESTART}
    };
    spec.blobs = {
        {"CURRENTGROUNDCFG", &arp::SYSINFOTABLE::CURRENTGROUNDCFG}
    };
    return spec;
}

// 表 PICFILEINFO，主键 PICID。画面内容 PICCONTENT、QTCONTENT 按字节装载。
TableSpec<arp::PICFILEINFO> picFileInfoSpec() {
    TableSpec<arp::PICFILEINFO> spec;
    spec.tableName = "PICFILEINFO";
    spec.keyName = "PICID";
    spec.ints = {
        {"PICID", &arp::PICFILEINFO::PICID},
        {"SITEID", &arp::PICFILEINFO::SITEID},
        {"PICTYPE", &arp::PICFILEINFO::PICTYPE}
    };
    spec.texts = {
        {"PICFILENAME", &arp::PICFILEINFO::PICFILENAME},
        {"PICVERSIONINFO", &arp::PICFILEINFO::PICVERSIONINFO}
    };
    spec.times = {
        {"LASTSAVETIME", &arp::PICFILEINFO::LASTSAVETIME}
    };
    spec.blobs = {
        {"PICCONTENT", &arp::PICFILEINFO::PICCONTENT},
        {"QTCONTENT", &arp::PICFILEINFO::QTCONTENT}
    };
    return spec;
}

// 表 SYMBOLFILEINFO，主键 GRAID。图元文件信息。
TableSpec<arp::SYMBOLFILEINFO> symbolFileInfoSpec() {
    TableSpec<arp::SYMBOLFILEINFO> spec;
    spec.tableName = "SYMBOLFILEINFO";
    spec.keyName = "GRAID";
    spec.ints = {
        {"GRAID", &arp::SYMBOLFILEINFO::GRAID},
        {"FILEID", &arp::SYMBOLFILEINFO::FILEID},
        {"GRATYPE", &arp::SYMBOLFILEINFO::GRATYPE},
        {"GRPID", &arp::SYMBOLFILEINFO::GRPID}
    };
    spec.texts = {
        {"GRANAME", &arp::SYMBOLFILEINFO::GRANAME},
        {"REMARK", &arp::SYMBOLFILEINFO::REMARK}
    };
    return spec;
}

// 表 SYMBOLGRPINFO，主键 GRPID。符号组。
TableSpec<arp::SYMBOLGRPINFO> symbolGrpInfoSpec() {
    TableSpec<arp::SYMBOLGRPINFO> spec;
    spec.tableName = "SYMBOLGRPINFO";
    spec.keyName = "GRPID";
    spec.ints = {
        {"GRPID", &arp::SYMBOLGRPINFO::GRPID}
    };
    spec.texts = {
        {"GRPNAME", &arp::SYMBOLGRPINFO::GRPNAME},
        {"REMARK", &arp::SYMBOLGRPINFO::REMARK}
    };
    return spec;
}

// 表 SYMBOLGRPPOLICYINFO，主键 ID。符号组策略；REMARK 在本库里保存策略编码，L4 按它查策略。
TableSpec<arp::SYMBOLGRPPOLICYINFO> symbolGrpPolicyInfoSpec() {
    TableSpec<arp::SYMBOLGRPPOLICYINFO> spec;
    spec.tableName = "SYMBOLGRPPOLICYINFO";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::SYMBOLGRPPOLICYINFO::ID},
        {"GRPID", &arp::SYMBOLGRPPOLICYINFO::GRPID},
        {"POLID", &arp::SYMBOLGRPPOLICYINFO::POLID}
    };
    spec.texts = {
        {"REMARK", &arp::SYMBOLGRPPOLICYINFO::REMARK}
    };
    return spec;
}

// 表 SIGNDATA，主键 LOCALID。当前挂牌。
TableSpec<arp::SIGNDATA> signDataSpec() {
    TableSpec<arp::SIGNDATA> spec;
    spec.tableName = "SIGNDATA";
    spec.keyName = "LOCALID";
    spec.ints = {
        {"LOCALID", &arp::SIGNDATA::LOCALID},
        {"REMOTEID", &arp::SIGNDATA::REMOTEID},
        {"SIGNINDEX", &arp::SIGNDATA::SIGNINDEX},
        {"SIGNTYPE", &arp::SIGNDATA::SIGNTYPE},
        {"POINTX", &arp::SIGNDATA::POINTX},
        {"POINTY", &arp::SIGNDATA::POINTY},
        {"TEXTCOLOR", &arp::SIGNDATA::TEXTCOLOR},
        {"BACKCOLOR", &arp::SIGNDATA::BACKCOLOR},
        {"SHOWTEXT", &arp::SIGNDATA::SHOWTEXT},
        {"NOACTIVE", &arp::SIGNDATA::NOACTIVE}
    };
    spec.texts = {
        {"PICNAME", &arp::SIGNDATA::PICNAME},
        {"TEXTNAME", &arp::SIGNDATA::TEXTNAME}
    };
    return spec;
}

// 表 CFGHOST，主键 ID。对上监控转发通道。
TableSpec<arp::acquire::CFGHOST> hostSpec() {
    TableSpec<arp::acquire::CFGHOST> spec;
    spec.tableName = "CFGHOST";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::acquire::CFGHOST::ID},
        {"SITEID", &arp::acquire::CFGHOST::SITEID},
        {"NODEALIAID", &arp::acquire::CFGHOST::NODEALIAID},
        {"HOSTNO", &arp::acquire::CFGHOST::HOSTNO},
        {"ISUSED", &arp::acquire::CFGHOST::ISUSED},
        {"PROTOCOLID", &arp::acquire::CFGHOST::PROTOCOLID},
        {"MASTERSTATIONID", &arp::acquire::CFGHOST::MASTERSTATIONID},
        {"SLAVESTATIONID", &arp::acquire::CFGHOST::SLAVESTATIONID},
        {"DDNO", &arp::acquire::CFGHOST::DDNO},
        {"MASTERPORTINSECTID", &arp::acquire::CFGHOST::MASTERPORTINSECTID},
        {"SLAVEPORTINSECTID", &arp::acquire::CFGHOST::SLAVEPORTINSECTID},
        {"FULLSCALE", &arp::acquire::CFGHOST::FULLSCALE},
        {"FILTERYXSTATE", &arp::acquire::CFGHOST::FILTERYXSTATE},
        {"CHECKYKLOCK", &arp::acquire::CFGHOST::CHECKYKLOCK},
        {"SECTID", &arp::acquire::CFGHOST::SECTID},
        {"HOSTUPTYPE", &arp::acquire::CFGHOST::HOSTUPTYPE},
        {"HOSTUPSUBTYPE", &arp::acquire::CFGHOST::HOSTUPSUBTYPE},
        {"UNITFORWARDINFOFILEID", &arp::acquire::CFGHOST::UNITFORWARDINFOFILEID}
    };
    spec.texts = {
        {"RES", &arp::acquire::CFGHOST::RES},
        {"NETPORTPARAM", &arp::acquire::CFGHOST::NETPORTPARAM},
        {"FILTERYX", &arp::acquire::CFGHOST::FILTERYX},
        {"NEWRES", &arp::acquire::CFGHOST::NEWRES},
        {"RESINFO", &arp::acquire::CFGHOST::RESINFO},
        {"HOSTPORTDESCRIPTION", &arp::acquire::CFGHOST::HOSTPORTDESCRIPTION}
    };
    return spec;
}

// 表 CFGDIAODU，主键 DIAODUID。调度转发表头。
TableSpec<arp::acquire::CFGDIAODU> dispatchSpec() {
    TableSpec<arp::acquire::CFGDIAODU> spec;
    spec.tableName = "CFGDIAODU";
    spec.keyName = "DIAODUID";
    spec.ints = {
        {"DIAODUID", &arp::acquire::CFGDIAODU::DIAODUID},
        {"SITEID", &arp::acquire::CFGDIAODU::SITEID},
        {"NODEALIAID", &arp::acquire::CFGDIAODU::NODEALIAID},
        {"DDNO", &arp::acquire::CFGDIAODU::DDNO},
        {"SECTALIAID", &arp::acquire::CFGDIAODU::SECTALIAID},
        {"MASTERPORTINSECTID", &arp::acquire::CFGDIAODU::MASTERPORTINSECTID},
        {"SLAVEPORTINSECTID", &arp::acquire::CFGDIAODU::SLAVEPORTINSECTID},
        {"MASTERSTATIONID", &arp::acquire::CFGDIAODU::MASTERSTATIONID},
        {"SLAVESTATIONID", &arp::acquire::CFGDIAODU::SLAVESTATIONID},
        {"NUMYC_A", &arp::acquire::CFGDIAODU::NUMYC_A},
        {"NUMYC_B", &arp::acquire::CFGDIAODU::NUMYC_B},
        {"NUMYC_C", &arp::acquire::CFGDIAODU::NUMYC_C},
        {"NUMYX_SP", &arp::acquire::CFGDIAODU::NUMYX_SP},
        {"NUMYX_DP", &arp::acquire::CFGDIAODU::NUMYX_DP},
        {"NUMYX_EV", &arp::acquire::CFGDIAODU::NUMYX_EV},
        {"ISUSED", &arp::acquire::CFGDIAODU::ISUSED},
        {"PROTOCOLID", &arp::acquire::CFGDIAODU::PROTOCOLID},
        {"IFFROMHT", &arp::acquire::CFGDIAODU::IFFROMHT}
    };

    spec.texts = {
        {"RES", &arp::acquire::CFGDIAODU::RES}
    };

    return spec;
}


// 表 CFGDIAODUSIG，主键 ID。调度转发信号。
TableSpec<arp::acquire::CFGDIAODUSIG> dispatchSignalSpec() {
    TableSpec<arp::acquire::CFGDIAODUSIG> spec;
    spec.tableName = "CFGDIAODUSIG";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::acquire::CFGDIAODUSIG::ID},
        {"SITEID", &arp::acquire::CFGDIAODUSIG::SITEID},
        {"NODEALIAID", &arp::acquire::CFGDIAODUSIG::NODEALIAID},
        {"DDSEQID", &arp::acquire::CFGDIAODUSIG::DDSEQID},
        {"HTSEQID", &arp::acquire::CFGDIAODUSIG::HTSEQID},
        {"SIGTYPE", &arp::acquire::CFGDIAODUSIG::SIGTYPE},
        {"DDNO", &arp::acquire::CFGDIAODUSIG::DDNO},
        {"UNITID", &arp::acquire::CFGDIAODUSIG::UNITID},
        {"CHANNELID", &arp::acquire::CFGDIAODUSIG::CHANNELID},
        {"VALIDFLAG", &arp::acquire::CFGDIAODUSIG::VALIDFLAG},
        {"DDFUN", &arp::acquire::CFGDIAODUSIG::DDFUN},
        {"DDINF", &arp::acquire::CFGDIAODUSIG::DDINF},
        {"UNITLOGICID", &arp::acquire::CFGDIAODUSIG::UNITLOGICID},
        {"SIGSUBTYPE", &arp::acquire::CFGDIAODUSIG::SIGSUBTYPE},
        {"CPUADR", &arp::acquire::CFGDIAODUSIG::CPUADR},
        {"YCSCOPE", &arp::acquire::CFGDIAODUSIG::YCSCOPE},
        {"YXSOETRANSFER", &arp::acquire::CFGDIAODUSIG::YXSOETRANSFER},
        {"LOCKSVG", &arp::acquire::CFGDIAODUSIG::LOCKSVG}
    };

    spec.reals = {
        {"SCALE", &arp::acquire::CFGDIAODUSIG::SCALE},
        {"YCPTORCT", &arp::acquire::CFGDIAODUSIG::YCPTORCT},
        {"YCOFF", &arp::acquire::CFGDIAODUSIG::YCOFF},
        {"YCRANGE", &arp::acquire::CFGDIAODUSIG::YCRANGE}
    };

    spec.texts = {
        {"CHANNELNAME", &arp::acquire::CFGDIAODUSIG::CHANNELNAME},
        {"UNITNAME", &arp::acquire::CFGDIAODUSIG::UNITNAME},
        {"MMSVARNAME", &arp::acquire::CFGDIAODUSIG::MMSVARNAME}
    };

    return spec;
}


// 表 YCDDSCOPEMODEL（遥测调度范围）。导出里没有主键约束，只有 ID 非空，按 ID 排序。
TableSpec<arp::acquire::YCDDSCOPEMODEL> dispatchScopeModelSpec() {
    TableSpec<arp::acquire::YCDDSCOPEMODEL> spec;
    spec.tableName = "YCDDSCOPEMODEL";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::acquire::YCDDSCOPEMODEL::ID},
        {"DDSCOPE", &arp::acquire::YCDDSCOPEMODEL::DDSCOPE}
    };

    spec.texts = {
        {"YCPROPERTYNAME", &arp::acquire::YCDDSCOPEMODEL::YCPROPERTYNAME},
        {"TAGINFO", &arp::acquire::YCDDSCOPEMODEL::TAGINFO}
    };

    return spec;
}

// 表 RTCALCULATION。导出里没有主键约束，按 CALCID 排序；表达式与中间码都是 BLOB。
TableSpec<arp::RTCALCULATION> rtCalculationSpec() {
    TableSpec<arp::RTCALCULATION> spec;
    spec.tableName = "RTCALCULATION";
    spec.keyName = "CALCID";
    spec.ints = {
        {"CALCID", &arp::RTCALCULATION::CALCID},
        {"SITEID", &arp::RTCALCULATION::SITEID},
        {"EQUIPID", &arp::RTCALCULATION::EQUIPID},
        {"SIGNALTYPE", &arp::RTCALCULATION::SIGNALTYPE},
        {"SIGNALID", &arp::RTCALCULATION::SIGNALID}
    };
    spec.blobs = {
        {"EXPRESSION", &arp::RTCALCULATION::EXPRESSION},
        {"MIDCODE", &arp::RTCALCULATION::MIDCODE},
        {"EXPSHARE", &arp::RTCALCULATION::EXPSHARE},
        {"SHAREMIDCODEUNIT", &arp::RTCALCULATION::SHAREMIDCODEUNIT},
        {"EXPSPLIT", &arp::RTCALCULATION::EXPSPLIT},
        {"SPLITMIDCODE", &arp::RTCALCULATION::SPLITMIDCODE},
        {"SHAREMIDCODEHMI", &arp::RTCALCULATION::SHAREMIDCODEHMI}
    };
    return spec;
}

// 表 FUNCTABLE，主键 FUNCID。计算量里调用的自定义函数：表达式与中间码是 BLOB。
TableSpec<arp::FUNCTABLE> funcTableSpec() {
    TableSpec<arp::FUNCTABLE> spec;
    spec.tableName = "FUNCTABLE";
    spec.keyName = "FUNCID";
    spec.ints = {
        {"FUNCID", &arp::FUNCTABLE::FUNCID},
        {"DATATYPE", &arp::FUNCTABLE::DATATYPE}
    };
    spec.texts = {
        {"NAME", &arp::FUNCTABLE::NAME},
        {"EXPLAIN", &arp::FUNCTABLE::EXPLAIN},
        {"VARTYPE", &arp::FUNCTABLE::VARTYPE}
    };
    spec.blobs = {
        {"MIDCODE", &arp::FUNCTABLE::MIDCODE},
        {"EXPRESSION", &arp::FUNCTABLE::EXPRESSION}
    };
    return spec;
}

// 表 STDVALUNIT，主键 VALUNITID。遥测、遥脉的 SIGUNITNAMEID 指向这里。
TableSpec<arp::STDVALUNIT> stdValUnitSpec() {
    TableSpec<arp::STDVALUNIT> spec;
    spec.tableName = "STDVALUNIT";
    spec.keyName = "VALUNITID";
    spec.ints = {
        {"VALUNITID", &arp::STDVALUNIT::VALUNITID}
    };
    spec.texts = {
        {"VALUNITNAME", &arp::STDVALUNIT::VALUNITNAME},
        {"TAGINFO", &arp::STDVALUNIT::TAGINFO}
    };
    return spec;
}

// 表 CFGUNITMODEL，主键 UNITMODELID。装置型号模板（UNITTYPE=6 为 IEC 61850 型号）。
TableSpec<arp::CFGUNITMODEL> cfgUnitModelSpec() {
    TableSpec<arp::CFGUNITMODEL> spec;
    spec.tableName = "CFGUNITMODEL";
    spec.keyName = "UNITMODELID";
    spec.ints = {
        {"UNITMODELID", &arp::CFGUNITMODEL::UNITMODELID},
        {"BHEVENTTERMINALSTART", &arp::CFGUNITMODEL::BHEVENTTERMINALSTART},
        {"BHSELFTERMINALSTART", &arp::CFGUNITMODEL::BHSELFTERMINALSTART},
        {"UNITTYPE", &arp::CFGUNITMODEL::UNITTYPE},
        {"SUPPORTOPERPROP", &arp::CFGUNITMODEL::SUPPORTOPERPROP},
        {"VIRTUALFLAG", &arp::CFGUNITMODEL::VIRTUALFLAG},
        {"INFSIZE", &arp::CFGUNITMODEL::INFSIZE},
        {"SELFCHECKOFFSET", &arp::CFGUNITMODEL::SELFCHECKOFFSET},
        {"IFPOLLINGTIME", &arp::CFGUNITMODEL::IFPOLLINGTIME},
        {"RETURNTYPE", &arp::CFGUNITMODEL::RETURNTYPE},
        {"RES1", &arp::CFGUNITMODEL::RES1},
        {"RES2", &arp::CFGUNITMODEL::RES2},
        {"RES3", &arp::CFGUNITMODEL::RES3},
        {"RES4", &arp::CFGUNITMODEL::RES4},
        {"RES5", &arp::CFGUNITMODEL::RES5},
        {"ID", &arp::CFGUNITMODEL::ID}
    };
    spec.texts = {
        {"UNITMODELNAME", &arp::CFGUNITMODEL::UNITMODELNAME},
        {"COMPANYNAME", &arp::CFGUNITMODEL::COMPANYNAME},
        {"COMPENSATE", &arp::CFGUNITMODEL::COMPENSATE},
        {"RES", &arp::CFGUNITMODEL::RES},
        {"SERVERNAME61850", &arp::CFGUNITMODEL::SERVERNAME61850},
        {"RESINFO", &arp::CFGUNITMODEL::RESINFO}
    };
    spec.blobs = {
        {"ICDFILE", &arp::CFGUNITMODEL::ICDFILE}
    };
    return spec;
}

// 表 LDTABLE61850，主键 ID。IEC 61850 逻辑设备引用。
TableSpec<arp::acquire::LDTABLE61850> ldTable61850Spec() {
    TableSpec<arp::acquire::LDTABLE61850> spec;
    spec.tableName = "LDTABLE61850";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::acquire::LDTABLE61850::ID},
        {"MODELID", &arp::acquire::LDTABLE61850::MODELID}
    };
    spec.texts = {
        {"LDREF", &arp::acquire::LDTABLE61850::LDREF}
    };
    return spec;
}

// 表 RCBTABLE61850，主键 ID。IEC 61850 报告控制块。
TableSpec<arp::acquire::RCBTABLE61850> rcbTable61850Spec() {
    TableSpec<arp::acquire::RCBTABLE61850> spec;
    spec.tableName = "RCBTABLE61850";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::acquire::RCBTABLE61850::ID},
        {"MODELID", &arp::acquire::RCBTABLE61850::MODELID}
    };
    spec.texts = {
        {"LDNAME", &arp::acquire::RCBTABLE61850::LDNAME},
        {"RCBNAME", &arp::acquire::RCBTABLE61850::RCBNAME},
        {"DATASETNAME", &arp::acquire::RCBTABLE61850::DATASETNAME}
    };
    return spec;
}

// 表 GOCBTABLE61850，主键 ID。IEC 61850 GOOSE 控制块。
TableSpec<arp::acquire::GOCBTABLE61850> gocbTable61850Spec() {
    TableSpec<arp::acquire::GOCBTABLE61850> spec;
    spec.tableName = "GOCBTABLE61850";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::acquire::GOCBTABLE61850::ID},
        {"MODELID", &arp::acquire::GOCBTABLE61850::MODELID}
    };
    spec.texts = {
        {"LDNAME", &arp::acquire::GOCBTABLE61850::LDNAME},
        {"GOCBNAME", &arp::acquire::GOCBTABLE61850::GOCBNAME},
        {"DATASETNAME", &arp::acquire::GOCBTABLE61850::DATASETNAME},
        {"APPID", &arp::acquire::GOCBTABLE61850::APPID}
    };
    return spec;
}

// 表 SGCBTABLE61850，主键 ID。IEC 61850 定值组控制块。
TableSpec<arp::acquire::SGCBTABLE61850> sgcbTable61850Spec() {
    TableSpec<arp::acquire::SGCBTABLE61850> spec;
    spec.tableName = "SGCBTABLE61850";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::acquire::SGCBTABLE61850::ID},
        {"DEVICEID", &arp::acquire::SGCBTABLE61850::DEVICEID},
        {"MODELID", &arp::acquire::SGCBTABLE61850::MODELID}
    };
    spec.texts = {
        {"LDNAME", &arp::acquire::SGCBTABLE61850::LDNAME},
        {"SGCBNAME", &arp::acquire::SGCBTABLE61850::SGCBNAME}
    };
    return spec;
}

// 表 VARASSOCTABLE61850，主键 ID。IEC 61850 变量关联。
TableSpec<arp::acquire::VARASSOCTABLE61850> varAssocTable61850Spec() {
    TableSpec<arp::acquire::VARASSOCTABLE61850> spec;
    spec.tableName = "VARASSOCTABLE61850";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::acquire::VARASSOCTABLE61850::ID},
        {"SCADALINKID", &arp::acquire::VARASSOCTABLE61850::SCADALINKID},
        {"DEVICEID", &arp::acquire::VARASSOCTABLE61850::DEVICEID},
        {"MODELID", &arp::acquire::VARASSOCTABLE61850::MODELID},
        {"APPDATATYPE", &arp::acquire::VARASSOCTABLE61850::APPDATATYPE},
        {"MMSDATATYPE", &arp::acquire::VARASSOCTABLE61850::MMSDATATYPE}
    };
    spec.texts = {
        {"MMSVARNAME", &arp::acquire::VARASSOCTABLE61850::MMSVARNAME},
        {"DATASETNAME", &arp::acquire::VARASSOCTABLE61850::DATASETNAME},
        {"MMSLEVEL", &arp::acquire::VARASSOCTABLE61850::MMSLEVEL}
    };
    return spec;
}

// 表 SOEASSOCTABLE61850，主键 ID。IEC 61850 事件关联。
TableSpec<arp::acquire::SOEASSOCTABLE61850> soeAssocTable61850Spec() {
    TableSpec<arp::acquire::SOEASSOCTABLE61850> spec;
    spec.tableName = "SOEASSOCTABLE61850";
    spec.keyName = "ID";
    spec.ints = {
        {"ID", &arp::acquire::SOEASSOCTABLE61850::ID},
        {"SCADALINKID", &arp::acquire::SOEASSOCTABLE61850::SCADALINKID},
        {"DEVICEID", &arp::acquire::SOEASSOCTABLE61850::DEVICEID},
        {"MODELID", &arp::acquire::SOEASSOCTABLE61850::MODELID},
        {"STATEIDX", &arp::acquire::SOEASSOCTABLE61850::STATEIDX}
    };
    spec.texts = {
        {"DATASETNAME", &arp::acquire::SOEASSOCTABLE61850::DATASETNAME},
        {"STVALLEVEL", &arp::acquire::SOEASSOCTABLE61850::STVALLEVEL},
        {"QLEVEL", &arp::acquire::SOEASSOCTABLE61850::QLEVEL},
        {"TLEVEL", &arp::acquire::SOEASSOCTABLE61850::TLEVEL}
    };
    return spec;
}

} // namespace config
} // namespace arp
