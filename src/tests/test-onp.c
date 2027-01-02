#include <stdio.h>
#include <string.h>

#include <lib/tests.h>
#include <onn.h>
#include <onn-test.h>
#include <onp.h>
#include <onx/time.h>

#include "host-onp.h"

bool onp_test_loop(void);
void onp_test_send_observe(char* uid, char* device);
void onp_test_send_object(char* uid, char* device);

void run_onp_obs_uid_tests(void) {

  object* subject=object_new_from(
    "UID: uid-onp-basic-exchange Ver: 1 x: 32");
  tests_assert(subject && object_is_local(subject),
               "creates the local object used for the OBS/UID exchange");
  if(!subject) return;

  host_onp_clear_transmissions();
  host_onp_forward_object_sends(true);
  tests_assert(host_onp_receive("OBS: uid-onp-basic-exchange"),
               "queues an OBS without its required Devices field");
  time_delay_ms(10);
  onp_test_loop();
  tests_assert_equal_num(host_onp_transmission_count(), 0,
                         "an OBS without Devices is ignored");

  tests_assert(host_onp_receive(
                 "UID: uid-onp-missing-devices Ver: 1 x: 32"),
               "queues a UID object without its required Devices field");
  time_delay_ms(10);
  onp_test_loop();
  tests_assert(!onn_test_get_object("uid-onp-missing-devices"),
               "a UID object without Devices is rejected");

  tests_assert(host_onp_receive(
                 "OBS: uid-onp-basic-exchange Devices: uid-onp-basic-peer"),
               "queues an OBS for the local object");
  time_delay_ms(10);
  onp_test_loop();

  tests_assert_equal_num(host_onp_transmission_count(), 1,
                         "OBS returns one UID object");
  const char* first=host_onp_transmission(0);
  tests_assert(first &&
               !strncmp(first, "UID: uid-onp-basic-exchange ",
                         strlen("UID: uid-onp-basic-exchange ")),
               "OBS response identifies the requested object");
  char owner_field[MAX_UID_LEN+32];
  snprintf(owner_field, sizeof(owner_field), " Ver: 1 Owner: %s Devices:",
           object_property(onn_device_object, "UID"));
  tests_assert(first && strstr(first, owner_field),
               "first UID response carries version 1, Owner and Devices");
  tests_assert(first && strstr(first, " x: 32"),
               "first UID response carries x equal to 32");

  char devices_field[MAX_UID_LEN+16];
  snprintf(devices_field, sizeof(devices_field), " Devices: %s ",
           object_property(onn_device_object, "UID"));
  tests_assert(first && strstr(first, devices_field),
               "UID response identifies this device in its Devices field");

  host_onp_clear_transmissions();
  tests_assert_equal_num(object_property_set(subject, "x", "33"),
                         OBJECT_EDIT_CHANGED,
                         "updates the object's x property from 32 to 33");
  tests_assert_equal(object_property(subject, "Ver"), "2",
                     "updating x increments the object version");

  onn_loop();
  time_delay_ms(10);
  onp_test_loop();
  host_onp_forward_object_sends(false);

  tests_assert_equal_num(host_onp_transmission_count(), 1,
                         "updating x sends one updated UID object");
  const char* second=host_onp_transmission(0);
  tests_assert(second &&
               !strncmp(second, "UID: uid-onp-basic-exchange ",
                         strlen("UID: uid-onp-basic-exchange ")),
               "updated response identifies the same object");
  snprintf(owner_field, sizeof(owner_field), " Ver: 2 Owner: %s Devices:",
           object_property(onn_device_object, "UID"));
  tests_assert(second && strstr(second, owner_field),
               "updated UID response carries version 2, Owner and Devices");
  tests_assert(second && strstr(second, " x: 33"),
               "updated UID response carries x equal to 33");
}

void run_onp_local_root_inbound_tests(void) {
  tests_assert(!onn_local_root(false),
               "ONP root-ingress tests begin without a local root");

  tests_assert(host_onp_receive("OBS: uid-0 Devices: uid-onp-root-observer"),
               "queues an incoming observation for the reserved root UID");
  onp_test_loop();
  tests_assert(!onn_local_root(false),
               "incoming root observation does not create or persist a remote shell");

  tests_assert(host_onp_receive(
                 "UID: uid-0 Ver: 99 Owner: uid-onp-root-sender Devices: uid-onp-root-sender type: remote-root"),
               "queues an incoming object for the reserved root UID");
  onp_test_loop();
  tests_assert(!onn_local_root(false),
               "incoming root object does not create or persist a remote replica");

  tests_assert(host_onp_receive(
                 "OBS: uid-onp-observe-control Devices: uid-onp-observer"),
               "queues an ordinary incoming observation");
  onp_test_loop();
  object* shell = onn_test_get_object("uid-onp-observe-control");
  tests_assert(shell && object_is_shell(shell),
               "ordinary ONP observations still create remote shells");

  tests_assert(host_onp_receive(
                 "UID: uid-onp-object-control Ver: 1 Owner: uid-onp-object-sender Devices: uid-onp-object-sender type: remote-replica"),
               "queues an ordinary incoming object");
  onp_test_loop();
  object* replica = onn_test_get_object("uid-onp-object-control");
  tests_assert(replica && object_is_remote(replica),
               "ordinary ONP objects still create remote replicas");
  tests_assert(!onn_local_root(false),
               "ordinary remote traffic leaves the reserved local root absent");
}

void run_onp_local_root_outbound_tests(void) {
  object* local_root = onn_local_root(false);
  tests_assert(local_root && object_is_local(local_root),
               "ONP root-egress tests find the canonical local root");
  if(!local_root) return;

  tests_assert(host_onp_receive("OBS: uid-0 Devices: uid-onp-root-observer-existing"),
               "queues a root observation while the local root exists");
  onp_test_loop();
  tests_assert(onn_local_root(false) == local_root,
               "incoming root observation cannot replace the local root");
  char root_text[MAX_OBJ_TEXT_LEN];
  object_to_text(local_root, root_text, sizeof(root_text), OBJECT_TO_TEXT_PERSIST);
  tests_assert(!strstr(root_text, "uid-onp-root-observer-existing"),
               "incoming root observation cannot register a remote observer");

  tests_assert(host_onp_receive(
                 "UID: uid-0 Ver: 99 Owner: uid-onp-root-sender Devices: uid-onp-root-sender-existing type: remote-root compromised: yes"),
               "queues a root object while the local root exists");
  onp_test_loop();
  tests_assert(onn_local_root(false) == local_root,
               "incoming root object cannot replace the local root");
  tests_assert(object_is_local(local_root),
               "incoming root object cannot turn the local root into a replica");
  tests_assert_equal(object_property(local_root, "xyz"), "abc",
                     "incoming root object cannot overwrite local root properties");

  host_onp_clear_transmissions();
  onp_test_send_observe("uid-onp-observe-outgoing-control", "uid-onp-peer");
  time_delay_ms(10);
  onp_test_loop();
  tests_assert_equal_num(host_onp_transmission_count(), 1,
                         "ordinary ONP observations are transmitted");
  const char* observation = host_onp_transmission(0);
  tests_assert(observation &&
               !strncmp(observation, "OBS: uid-onp-observe-outgoing-control",
                         strlen("OBS: uid-onp-observe-outgoing-control")),
               "ordinary ONP observation uses the OBS wire format");

  host_onp_clear_transmissions();
  onp_test_send_observe(ONN_LOCAL_ROOT_UID, "uid-onp-peer");
  time_delay_ms(10);
  onp_test_loop();
  tests_assert_equal_num(host_onp_transmission_count(), 0,
                         "ONP never transmits an observation for the local root");

  object* outgoing = object_new("uid-onp-object-outgoing-control", 0, "test");
  tests_assert(outgoing != 0, "creates a local object for the ONP send control");
  if(outgoing) {
    host_onp_clear_transmissions();
    onp_test_send_object("uid-onp-object-outgoing-control", "uid-onp-peer");
    time_delay_ms(10);
    onp_test_loop();
    tests_assert_equal_num(host_onp_transmission_count(), 1,
                           "ordinary local ONP objects are transmitted");
    const char* object_packet = host_onp_transmission(0);
    tests_assert(object_packet &&
                 !strncmp(object_packet, "UID: uid-onp-object-outgoing-control",
                           strlen("UID: uid-onp-object-outgoing-control")),
                 "ordinary ONP object uses the UID wire format");
  }

  host_onp_clear_transmissions();
  onp_test_send_object(ONN_LOCAL_ROOT_UID, "uid-onp-peer");
  time_delay_ms(10);
  onp_test_loop();
  tests_assert_equal_num(host_onp_transmission_count(), 0,
                         "ONP never transmits the local root object");
}
