#pragma once

#include "vulkyrie_macros.h"
#include "vlkypch.h"
#include "core/ecs/entity_manager.h"
#include "physics/components/ball_and_socket_joint_component_store.h"
#include "physics/components/fixed_joint_component_store.h"
#include "physics/components/hinge_joint_component_store.h"
#include "physics/components/joint_component_store.h"
#include "physics/components/body_component_store.h"
#include "physics/components/collider_component_store.h"
#include "physics/components/rigid_body_component_store.h"
#include "physics/components/slider_joint_component_store.h"
#include "physics/components/transform_component_store.h"
#include "physics/physics_context.h"
#include "physics/physics_world_settings.h"
#include "physics/systems/collision_system.h"
#include "physics/systems/constraint_solver_system.h"
#include "physics/systems/contact_solver_system.h"
#include "physics/systems/dynamics_system.h"
#include "physics/types/islands.h"

import vulkyrie.physics.world;
