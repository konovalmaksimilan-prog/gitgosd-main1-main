#pragma once

#include "profile.h"

// What a paid account is allowed to run. The loader writes plan= into
// %USERPROFILE%\.larphop\profile.txt. An old profile with no plan line keeps
// every feature and does not spam chat.
namespace License
{
    enum Bit
    {
        Changer = 1,
        Bhop = 2,
        Media = 4,
        Spam = 8
    };

    inline int Mask()
    {
        static long long seen = -1;
        static int mask = 0;
        const long long stamp = LarphopProfile::Now();
        if (seen == stamp)
            return mask;
        seen = stamp;

        const LarphopProfile::Session session = LarphopProfile::Read();
        if (!session.loaded || session.until <= 0 || LarphopProfile::Expired(session, stamp))
        {
            mask = 0;
            return mask;
        }

        const std::string& plan = session.plan;
        if (plan == "menu")
            mask = Changer | Bhop | Media | Spam;
        else if (plan == "bhop")
            mask = Bhop;
        else if (plan == "changer")
            mask = Changer;
        else if (plan == "full" || plan.empty())
            mask = Changer | Bhop | Media;
        else
            mask = 0;
        return mask;
    }

    inline bool Has(int bit)
    {
        return (Mask() & bit) != 0;
    }
}
