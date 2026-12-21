#include <gtest/gtest.h>

#include "GameNetwork/GenOnline/GenOnlineReadyLock.h"

TEST(GenOnlineReadyLock, FieldsStayLockedForThreeSecondsAfterReady)
{
	GenOnlineReadyLock lock;
	EXPECT_EQ(lock.Update(false, 1000), 0);
	EXPECT_EQ(lock.Update(true, 2000), GENONLINE_READY_LOCK_MS);
	EXPECT_EQ(lock.Update(true, 3000), 2000);
	EXPECT_EQ(lock.Update(true, 4999), 1);
	EXPECT_EQ(lock.Update(true, 5000), 0);
	EXPECT_EQ(lock.Update(true, 9000), 0);
}

TEST(GenOnlineReadyLock, CancellingReadyStartsTheNextLockFromZero)
{
	GenOnlineReadyLock lock;
	lock.Update(true, 0);
	EXPECT_EQ(lock.Update(true, 4000), 0);
	EXPECT_EQ(lock.Update(false, 4100), 0);
	EXPECT_EQ(lock.Update(true, 4200), GENONLINE_READY_LOCK_MS);
	EXPECT_EQ(lock.Update(true, 5200), 2000);
}

TEST(GenOnlineReadyLock, SecondsRoundUp)
{
	EXPECT_EQ(GenOnlineReadyLockSeconds(0), 0);
	EXPECT_EQ(GenOnlineReadyLockSeconds(1), 1);
	EXPECT_EQ(GenOnlineReadyLockSeconds(1000), 1);
	EXPECT_EQ(GenOnlineReadyLockSeconds(1001), 2);
	EXPECT_EQ(GenOnlineReadyLockSeconds(3000), 3);
}

TEST(GenOnlineReadyLock, OnlyTheExactMarkerStandsForTheHostStartNotice)
{
	EXPECT_TRUE(GenOnlineIsHostWantsToStartMarker(GenOnlineHostWantsToStartMarker()));
	EXPECT_FALSE(GenOnlineIsHostWantsToStartMarker("The host wants to start"));
	EXPECT_FALSE(GenOnlineIsHostWantsToStartMarker(""));
	EXPECT_FALSE(GenOnlineIsHostWantsToStartMarker(nullptr));
	EXPECT_FALSE(GenOnlineIsHostWantsToStartMarker("@@go:host_wants_to_start now"));
}
