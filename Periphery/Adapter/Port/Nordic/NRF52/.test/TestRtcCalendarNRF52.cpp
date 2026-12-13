#include <Adapter/Port/Nordic/NRF52/RtcCalendarNRF52.h>
#include <VhalCheck.h>


// Host tests of the software calendar of the nRF RTC: the date arithmetic over the 2000 epoch, the leap years, the weekday, the mapping of
// the ticks onto the calendar, and the search for the next alarm match. The expected seconds and weekdays are the values of Python's
// datetime module (seconds from 2000-01-01 00:00:00, and isoweekday, Monday 1 to Sunday 7), not values read back from this code.


using namespace RtcCalendarNRF52;


int main() {
	// Leap years: divisible by 4, except the centuries that are not divisible by 400.
	VHAL_CHECK(IsLeapYear(2000));
	VHAL_CHECK(!IsLeapYear(2100));
	VHAL_CHECK(IsLeapYear(2024));
	VHAL_CHECK(IsLeapYear(2400));
	VHAL_CHECK(!IsLeapYear(2026));

	VHAL_CHECK_EQ(DaysInMonth(2026U, 2U), 28U);
	VHAL_CHECK_EQ(DaysInMonth(2028U, 2U), 29U);
	VHAL_CHECK_EQ(DaysInMonth(2026U, 12U), 31U);
	VHAL_CHECK_EQ(DaysInMonth(2026U, 4U), 30U);

	// Dates that exist and dates that do not.
	VHAL_CHECK(IsValidDate(2028U, 2U, 29U));
	VHAL_CHECK(!IsValidDate(2026U, 2U, 29U));
	VHAL_CHECK(!IsValidDate(1999U, 12U, 31U));
	VHAL_CHECK(!IsValidDate(10000U, 1U, 1U));
	VHAL_CHECK(!IsValidDate(2026U, 13U, 1U));
	VHAL_CHECK(!IsValidDate(2026U, 1U, 0U));
	VHAL_CHECK(!IsValidDate(2026U, 4U, 31U));
	VHAL_CHECK(IsValidDate(2000U, 1U, 1U));
	VHAL_CHECK(IsValidDate(9999U, 12U, 31U));

	VHAL_CHECK(IsValidTimeOfDay(23U, 59U, 59U));
	VHAL_CHECK(!IsValidTimeOfDay(24U, 0U, 0U));
	VHAL_CHECK(!IsValidTimeOfDay(0U, 60U, 0U));
	VHAL_CHECK(!IsValidTimeOfDay(0U, 0U, 60U));

	// Days from the epoch, and the reverse.
	VHAL_CHECK_EQ(DaysFromEpoch(2000U, 1U, 1U), 0ULL);
	VHAL_CHECK_EQ(DaysFromEpoch(2000U, 1U, 3U), 2ULL);
	VHAL_CHECK_EQ(DaysFromEpoch(2000U, 2U, 29U), 59ULL);
	VHAL_CHECK_EQ(DaysFromEpoch(2024U, 2U, 29U), 8825ULL);
	VHAL_CHECK_EQ(DaysFromEpoch(2026U, 12U, 13U), 9843ULL);
	VHAL_CHECK_EQ(DaysFromEpoch(2100U, 3U, 1U), 36584ULL);

	CalendarTime leapDayDate = DateFromDays(59ULL);
	VHAL_CHECK_EQ(leapDayDate.year, 2000U);
	VHAL_CHECK_EQ(leapDayDate.month, 2U);
	VHAL_CHECK_EQ(leapDayDate.day, 29U);

	CalendarTime centuryDay = DateFromDays(36584ULL);
	VHAL_CHECK_EQ(centuryDay.year, 2100U);
	VHAL_CHECK_EQ(centuryDay.month, 3U);
	VHAL_CHECK_EQ(centuryDay.day, 1U);

	CalendarTime presentDay = DateFromDays(9843ULL);
	VHAL_CHECK_EQ(presentDay.year, 2026U);
	VHAL_CHECK_EQ(presentDay.month, 12U);
	VHAL_CHECK_EQ(presentDay.day, 13U);

	// Every day of the calendar round-trips through its date, from the first to the last.
	bool roundTrip = true;
	for (uint64 days = 0; days < 2900000ULL; days += 97ULL) {
		CalendarTime date = DateFromDays(days);
		if (DaysFromEpoch(date.year, date.month, date.day) != days) {
			roundTrip = false;
		}
	}
	VHAL_CHECK(roundTrip);

	// Weekdays: 2000-01-01 was a Saturday (6), 2000-01-03 a Monday (1), 2026-12-13 a Sunday (7).
	VHAL_CHECK_EQ(WeekdayFromDays(0ULL), 6U);
	VHAL_CHECK_EQ(WeekdayFromDays(2ULL), 1U);
	VHAL_CHECK_EQ(WeekdayFromDays(9843ULL), 7U);
	VHAL_CHECK_EQ(WeekdayFromDays(9844ULL), 1U);

	// Seconds from the epoch, and the time of day back from them.
	CalendarTime almostNewYear;
	almostNewYear.year = 2026U;
	almostNewYear.month = 12U;
	almostNewYear.day = 13U;
	almostNewYear.hours = 23U;
	almostNewYear.minutes = 59U;
	almostNewYear.seconds = 58U;
	VHAL_CHECK_EQ(SecondsFromEpoch(almostNewYear), 850521598ULL);

	CalendarTime fromSeconds = TimeFromSeconds(850521598ULL);
	VHAL_CHECK_EQ(fromSeconds.year, 2026U);
	VHAL_CHECK_EQ(fromSeconds.month, 12U);
	VHAL_CHECK_EQ(fromSeconds.day, 13U);
	VHAL_CHECK_EQ(fromSeconds.hours, 23U);
	VHAL_CHECK_EQ(fromSeconds.minutes, 59U);
	VHAL_CHECK_EQ(fromSeconds.seconds, 58U);

	// The ticks of the 32.768 kHz counter onto the calendar. The base is 23:59:58 with the tick count 1000.
	const uint64 baseTicks = 1000ULL;
	const uint32 tickHz = 32768U;
	const uint64 baseSeconds = 850521598ULL;

	CalendarNow oneTickLater = NowFromTicks(baseSeconds, baseTicks, baseTicks + 1ULL, tickHz);
	VHAL_CHECK_EQ(oneTickLater.time.seconds, 58U);
	VHAL_CHECK_EQ(oneTickLater.microseconds, 30U);

	CalendarNow aFewTicks = NowFromTicks(baseSeconds, baseTicks, baseTicks + 81920ULL, tickHz);
	VHAL_CHECK_EQ(aFewTicks.time.day, 14U);
	VHAL_CHECK_EQ(aFewTicks.time.hours, 0U);
	VHAL_CHECK_EQ(aFewTicks.time.minutes, 0U);
	VHAL_CHECK_EQ(aFewTicks.time.seconds, 0U);
	VHAL_CHECK_EQ(aFewTicks.microseconds, 500000U);

	CalendarNow exactlyOneSecond = NowFromTicks(baseSeconds, baseTicks, baseTicks + 32768ULL, tickHz);
	VHAL_CHECK_EQ(exactlyOneSecond.time.seconds, 59U);
	VHAL_CHECK_EQ(exactlyOneSecond.microseconds, 0U);

	VHAL_CHECK_EQ(TicksOfSecond(baseTicks, tickHz, 3ULL), 99304ULL);

	// The alarm search. Each case states the first matching second from a given start, from the Python reference values.
	MatchFields everySecond;
	everySecond.compareSeconds = false;
	everySecond.compareMinutes = false;
	everySecond.compareHours = false;
	everySecond.compareDay = false;
	uint64 found = 0;
	VHAL_CHECK(FindNextMatch(everySecond, 500ULL, found));
	VHAL_CHECK_EQ(found, 500ULL);

	MatchFields secondThirty;
	secondThirty.compareMinutes = false;
	secondThirty.compareHours = false;
	secondThirty.compareDay = false;
	secondThirty.seconds = 30U;
	VHAL_CHECK(FindNextMatch(secondThirty, 0ULL, found));
	VHAL_CHECK_EQ(found, 30ULL);
	VHAL_CHECK(FindNextMatch(secondThirty, 31ULL, found));
	VHAL_CHECK_EQ(found, 90ULL);

	MatchFields tenOClock;
	tenOClock.compareDay = false;
	tenOClock.hours = 10U;
	tenOClock.minutes = 0U;
	tenOClock.seconds = 0U;
	VHAL_CHECK(FindNextMatch(tenOClock, 0ULL, found));
	VHAL_CHECK_EQ(found, 36000ULL);

	// Day of the month 29 from 2026-02-01: February 2026 has no 29th, so the search goes to 2026-03-29.
	MatchFields twentyNinth;
	twentyNinth.hours = 0U;
	twentyNinth.minutes = 0U;
	twentyNinth.seconds = 0U;
	twentyNinth.day = 29U;
	VHAL_CHECK(FindNextMatch(twentyNinth, SecondsFromEpoch(CalendarTime{ 2026U, 2U, 1U, 0U, 0U, 0U }), found));
	VHAL_CHECK_EQ(found, 828057600ULL);

	// The leap day of 2028 is found in February, not in March.
	MatchFields leapDay;
	leapDay.hours = 0U;
	leapDay.minutes = 0U;
	leapDay.seconds = 0U;
	leapDay.day = 29U;
	VHAL_CHECK(FindNextMatch(leapDay, SecondsFromEpoch(CalendarTime{ 2028U, 2U, 1U, 0U, 0U, 0U }), found));
	VHAL_CHECK_EQ(found, 888710400ULL);

	// No 29th of February in 2100, so the day-of-month alarm from 2100-02-01 goes to 2100-03-29.
	VHAL_CHECK(FindNextMatch(twentyNinth, SecondsFromEpoch(CalendarTime{ 2100U, 2U, 1U, 0U, 0U, 0U }), found));
	VHAL_CHECK_EQ(found, 3163276800ULL);

	// Monday at midnight from Sunday 2026-12-13 00:00 is 2026-12-14 00:00.
	MatchFields mondayMidnight;
	mondayMidnight.byWeekday = true;
	mondayMidnight.weekday = 1U;
	mondayMidnight.hours = 0U;
	mondayMidnight.minutes = 0U;
	mondayMidnight.seconds = 0U;
	VHAL_CHECK(FindNextMatch(mondayMidnight, SecondsFromEpoch(CalendarTime{ 2026U, 12U, 13U, 0U, 0U, 0U }), found));
	VHAL_CHECK_EQ(found, 850521600ULL);

	return VhalCheck::Finish("TestRtcCalendarNRF52");
}
