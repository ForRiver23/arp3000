#include "arp/protocol/cp56time.h"

namespace arp {
namespace protocol {

SessionError encodeCp56(const QDateTime& time, quint8 out[7])
{
    return encodeCp56(time, Qt::UTC, out);
}

SessionError decodeCp56(const quint8 in[7], QDateTime* time, bool* invalid)
{
    return decodeCp56(in, Qt::UTC, time, invalid);
}

SessionError encodeCp56(const QDateTime& time, Qt::TimeSpec timeSpec, quint8 out[7])
{
    if (out == 0 || !time.isValid()) {
        return SessionRejected;
    }
    const QDateTime based = timeSpec == Qt::LocalTime ? time.toLocalTime() : time.toUTC();
    if (!based.isValid()) {
        return SessionRejected;
    }
    const QDate date = based.date();
    const QTime clock = based.time();
    if (date.year() < 2000 || date.year() > 2099) {
        return SessionRejected;
    }
    const int millisecond = clock.second() * 1000 + clock.msec();
    if (millisecond < 0 || millisecond > 59999) {
        return SessionRejected;
    }
    out[0] = static_cast<quint8>(millisecond & 0xFF);
    out[1] = static_cast<quint8>((millisecond >> 8) & 0xFF);
    out[2] = static_cast<quint8>(clock.minute() & 0x3F);
    out[3] = static_cast<quint8>(clock.hour() & 0x1F);
    const int dayOfWeek = date.dayOfWeek();
    out[4] = static_cast<quint8>((date.day() & 0x1F) | ((dayOfWeek & 0x07) << 5));
    out[5] = static_cast<quint8>(date.month() & 0x0F);
    out[6] = static_cast<quint8>((date.year() % 100) & 0x7F);
    return SessionOk;
}

SessionError decodeCp56(const quint8 in[7], Qt::TimeSpec timeSpec, QDateTime* time, bool* invalid)
{
    if (in == 0) {
        return SessionBadFrame;
    }
    const int millisecond = in[0] | (in[1] << 8);
    const bool timeInvalid = (in[2] & 0x80) != 0;
    const int minute = in[2] & 0x3F;
    const int hour = in[3] & 0x1F;
    const int day = in[4] & 0x1F;
    const int month = in[5] & 0x0F;
    const int year = 2000 + (in[6] & 0x7F);
    if (invalid != 0) {
        *invalid = timeInvalid;
    }
    if (millisecond > 59999 || minute > 59 || hour > 23 || day < 1 || day > 31 || month < 1 || month > 12) {
        return SessionBadFrame;
    }
    const QDate date(year, month, day);
    const QTime clock(hour, minute, millisecond / 1000, millisecond % 1000);
    if (!date.isValid() || !clock.isValid()) {
        return SessionBadFrame;
    }
    if (time != 0) {
        *time = QDateTime(date, clock, timeSpec == Qt::LocalTime ? Qt::LocalTime : Qt::UTC);
    }
    return SessionOk;
}

SessionError encodeCp32(const QDateTime& time, quint8 out[4])
{
    return encodeCp32(time, Qt::UTC, out);
}

SessionError encodeCp32(const QDateTime& time, Qt::TimeSpec timeSpec, quint8 out[4])
{
    if (out == 0) {
        return SessionRejected;
    }
    quint8 full[7];
    const SessionError error = encodeCp56(time, timeSpec, full);
    if (error != SessionOk) {
        return error;
    }
    out[0] = full[0];
    out[1] = full[1];
    out[2] = full[2];
    out[3] = full[3];
    return SessionOk;
}

SessionError decodeCp32(const quint8 in[4], int* millisecond, int* minute, int* hour, bool* invalid)
{
    if (in == 0) {
        return SessionBadFrame;
    }
    const int ms = in[0] | (in[1] << 8);
    const int min = in[2] & 0x3F;
    const int hr = in[3] & 0x1F;
    if (ms > 59999 || min > 59 || hr > 23) {
        return SessionBadFrame;
    }
    if (millisecond != 0) {
        *millisecond = ms;
    }
    if (minute != 0) {
        *minute = min;
    }
    if (hour != 0) {
        *hour = hr;
    }
    if (invalid != 0) {
        *invalid = (in[2] & 0x80) != 0;
    }
    return SessionOk;
}

}  // namespace protocol
}  // namespace arp
