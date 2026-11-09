#ifndef SAMPLE_SEED_H
#define SAMPLE_SEED_H

#include "arp_db_session.h"

#include <string>

namespace draw {

bool seed_sample(arp_db::Session& session, std::string* error);

}

#endif
