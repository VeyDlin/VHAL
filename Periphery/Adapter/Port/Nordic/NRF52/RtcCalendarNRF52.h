#pragma once
#include <Utilities/DataTypes.h>


// The software calendar of the nRF RTC. The RTC counts ticks, not dates, so the port keeps the calendar as a count of seconds from
// 2000-01-01 00:00:00 and maps the RTC ticks onto it. This file is the calendar arithmetic, with no register access, so the host
// tests build it. The calendar is proleptic Gregorian, for the years 2000 to 9999.
namespace RtcCalendarNRF52 {


inline constexpr uint16 firstYear = 2000;
inline constexpr uint16 lastYear = 9999;

inline constexpr uint64 secondsPerDay = 86400ULL;

// The days from 1970-01-01 to 2000-01-01.
inline constexpr int64 daysFrom1970To2000 = 10957;

// The calendar fields of one moment. Weekday is not stored: it is derived from the day count.
struct CalendarTime {
	uint16 year = 2000;
	uint8 month = 1;
	uint8 day = 1;
	uint8 hours = 0;
	uint8 minutes = 0;
	uint8 seconds = 0;
};


// A moment of the calendar: its fields, and the microseconds into the second.
struct CalendarNow {
	CalendarTime time;
	uint32 microseconds = 0;
};


// The fields an alarm compares. A field that is not compared matches every value. Weekday is Monday 1 to Sunday 7, and it is compared
// instead of the day of the month when byWeekday is set.
struct MatchFields {
	bool compareSeconds = true;
	bool compareMinutes = true;
	bool compareHours = true;
	bool compareDay = true;
	bool byWeekday = false;
	uint8 seconds = 0;
	uint8 minutes = 0;
	uint8 hours = 0;
	uint8 day = 1;
	uint8 weekday = 1;
};


inline bool IsLeapYear(uint16 year) {
	return (year % 4U == 0U && year % 100U != 0U) || year % 400U == 0U;
}


inline uint8 DaysInMonth(uint16 year, uint8 month) {
	constexpr uint8 days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	if (month == 2U && IsLeapYear(year)) {
		return 29U;
	}

	return days[month - 1U];
}


// True for a date in the calendar's years with a month and a day that exist.
inline bool IsValidDate(uint16 year, uint8 month, uint8 day) {
	if (year < firstYear || year > lastYear) {
		return false;
	}

	if (month < 1U || month > 12U) {
		return false;
	}

	return day >= 1U && day <= DaysInMonth(year, month);
}


inline bool IsValidTimeOfDay(uint8 hours, uint8 minutes, uint8 seconds) {
	return hours < 24U && minutes < 60U && seconds < 60U;
}


// The days from 2000-01-01 to the date (zero for 2000-01-01). The date must be valid. The civil-day method is the one of H. Hinnant's
// date algorithms: the 400-year eras, then the day of the year counted from March.
inline uint64 DaysFromEpoch(uint16 year, uint8 month, uint8 day) {
	int64 yearValue = static_cast<int64>(year);
	int64 monthValue = static_cast<int64>(month);
	int64 dayValue = static_cast<int64>(day);

	yearValue -= monthValue <= 2 ? 1 : 0;
	int64 era = (yearValue >= 0 ? yearValue : yearValue - 399) / 400;
	int64 yearOfEra = yearValue - era * 400;
	int64 monthIndex = monthValue > 2 ? monthValue - 3 : monthValue + 9;
	int64 dayOfYear = (153 * monthIndex + 2) / 5 + dayValue - 1;
	int64 dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
	int64 daysFrom1970 = era * 146097 + dayOfEra - 719468;

	return static_cast<uint64>(daysFrom1970 - daysFrom1970To2000);
}


// The date that is the given number of days after 2000-01-01, with the time of day left at midnight.
inline CalendarTime DateFromDays(uint64 days) {
	int64 shifted = static_cast<int64>(days) + daysFrom1970To2000 + 719468;
	int64 era = (shifted >= 0 ? shifted : shifted - 146096) / 146097;
	int64 dayOfEra = shifted - era * 146097;
	int64 yearOfEra = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
	int64 year = yearOfEra + era * 400;
	int64 dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
	int64 monthIndex = (5 * dayOfYear + 2) / 153;
	int64 day = dayOfYear - (153 * monthIndex + 2) / 5 + 1;
	int64 month = monthIndex < 10 ? monthIndex + 3 : monthIndex - 9;
	if (month <= 2) {
		year++;
	}

	CalendarTime date;
	date.year = static_cast<uint16>(year);
	date.month = static_cast<uint8>(month);
	date.day = static_cast<uint8>(day);
	return date;
}


// The weekday of a day count from 2000-01-01, Monday 1 to Sunday 7. 2000-01-01 was a Saturday.
inline uint8 WeekdayFromDays(uint64 days) {
	constexpr uint64 saturdayOffset = 5ULL;
	return static_cast<uint8>((days + saturdayOffset) % 7ULL + 1ULL);
}


inline uint64 SecondsFromEpoch(const CalendarTime& time) {
	uint64 days = DaysFromEpoch(time.year, time.month, time.day);
	return days * secondsPerDay + static_cast<uint64>(time.hours) * 3600ULL + static_cast<uint64>(time.minutes) * 60ULL +
		static_cast<uint64>(time.seconds);
}


inline CalendarTime TimeFromSeconds(uint64 seconds) {
	uint64 days = seconds / secondsPerDay;
	uint64 secondOfDay = seconds % secondsPerDay;

	CalendarTime time = DateFromDays(days);
	time.hours = static_cast<uint8>(secondOfDay / 3600ULL);
	time.minutes = static_cast<uint8>(secondOfDay % 3600ULL / 60ULL);
	time.seconds = static_cast<uint8>(secondOfDay % 60ULL);
	return time;
}


// The calendar at nowTicks. The base is the second that the calendar was set to, epochSecondsAtBase, and the tick count at which that
// second began, baseTicks. Each second of the calendar is tickHz ticks long, so the second boundaries fall on baseTicks plus whole
// multiples of tickHz. nowTicks must not be before baseTicks.
inline CalendarNow NowFromTicks(uint64 epochSecondsAtBase, uint64 baseTicks, uint64 nowTicks, uint32 tickHz) {
	uint64 elapsed = nowTicks - baseTicks;
	uint64 secondsAfterBase = elapsed / tickHz;
	uint64 tickInSecond = elapsed % tickHz;

	CalendarNow now;
	now.time = TimeFromSeconds(epochSecondsAtBase + secondsAfterBase);
	now.microseconds = static_cast<uint32>(tickInSecond * 1000000ULL / tickHz);
	return now;
}


// The tick count at which the calendar's second, secondsAfterBase seconds after the base, begins.
inline uint64 TicksOfSecond(uint64 baseTicks, uint32 tickHz, uint64 secondsAfterBase) {
	return baseTicks + secondsAfterBase * tickHz;
}


inline bool TimeOfDayMatches(const MatchFields& fields, uint8 hours, uint8 minutes, uint8 seconds) {
	if (fields.compareHours && fields.hours != hours) {
		return false;
	}

	if (fields.compareMinutes && fields.minutes != minutes) {
		return false;
	}

	return !fields.compareSeconds || fields.seconds == seconds;
}


// The first whole second, at or after notBeforeSeconds, whose calendar fields match. The search looks at most 4 years ahead, so a
// day of the month that exists in some month always finds its match, the leap day included. A field that is out of range never
// matches, so the caller validates the fields first. Returns false when no second in that span matches.
inline bool FindNextMatch(const MatchFields& fields, uint64 notBeforeSeconds, uint64& foundSeconds) {
	constexpr uint64 searchDays = 4ULL * 366ULL + 1ULL;
	uint64 firstDay = notBeforeSeconds / secondsPerDay;
	uint64 firstSecondOfDay = notBeforeSeconds % secondsPerDay;

	for (uint64 offset = 0; offset < searchDays; offset++) {
		uint64 day = firstDay + offset;
		CalendarTime date = DateFromDays(day);
		bool dayMatches = true;
		if (fields.compareDay) {
			if (fields.byWeekday) {
				dayMatches = WeekdayFromDays(day) == fields.weekday;
			} else {
				dayMatches = date.day == fields.day;
			}
		}

		if (!dayMatches) {
			continue;
		}

		uint64 startSecond = offset == 0U ? firstSecondOfDay : 0ULL;
		for (uint64 secondOfDay = startSecond; secondOfDay < secondsPerDay; secondOfDay++) {
			uint8 hours = static_cast<uint8>(secondOfDay / 3600ULL);
			uint8 minutes = static_cast<uint8>(secondOfDay % 3600ULL / 60ULL);
			uint8 seconds = static_cast<uint8>(secondOfDay % 60ULL);
			if (TimeOfDayMatches(fields, hours, minutes, seconds)) {
				foundSeconds = day * secondsPerDay + secondOfDay;
				return true;
			}
		}
	}

	return false;
}


}
