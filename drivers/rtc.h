#ifndef EF_RTC_H
#define EF_RTC_H
struct rtc_time {
    unsigned char sec, min, hour, day, month, year, wday;
};
void rtc_read(struct rtc_time *t);
#endif
