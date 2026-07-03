/***************************************************************************
 *                                  _   _ ____  _
 *  Project                     ___| | | |  _ \| |
 *                             / __| | | | |_) | |
 *                            | (__| |_| |  _ <| |___
 *                             \___|\___/|_| \_\_____|
 *
 * Copyright (C) Daniel Stenberg, <daniel@haxx.se>, et al.
 *
 * This software is licensed as described in the file COPYING, which
 * you should have received as part of this distribution. The terms
 * are also available at https://curl.se/docs/copyright.html.
 *
 * You may opt to use, copy, modify, merge, publish, distribute and/or sell
 * copies of the Software, and permit persons to whom the Software is
 * furnished to do so, under the terms of the COPYING file.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 * SPDX-License-Identifier: curl
 *
 ***************************************************************************/
#include "curl_setup.h"

#include "urldata.h"
#include "api.h"
#include "multiif.h"

struct Curl_eapi_fn_props {
  Curl_eapi_fn fn;
  BIT(data_is_killed); /* easy handle is killed in call */
  BIT(recurse);        /* may be called when another call is in progress */
  BIT(no_event_cb);    /* may not be called during an event callback */
  BIT(needs_conn);     /* easy handle needs to have a connection attached */
};

static const struct Curl_eapi_fn_props eapi_fn_props[CURL_EAPI_FN_LAST] = {
  /* function                   kill rec !ev con */
  { CURL_EAPI_FN_easy_cleanup,     1,  0,  0,  0 },
  { CURL_EAPI_FN_easy_duphandle,   0,  1,  0,  0 },
  { CURL_EAPI_FN_easy_getinfo,     0,  1,  0,  0 },
  { CURL_EAPI_FN_easy_pause,       0,  1,  1,  1 },
  { CURL_EAPI_FN_easy_perform_ev,  0,  0,  0,  0 },
  { CURL_EAPI_FN_easy_perform,     0,  0,  0,  0 },
  { CURL_EAPI_FN_easy_recv,        0,  0,  0,  0 },
  { CURL_EAPI_FN_easy_reset,       0,  0,  0,  0 },
  { CURL_EAPI_FN_easy_send,        0,  0,  0,  0 },
  { CURL_EAPI_FN_easy_setopt,      0,  1,  0,  0 },
  { CURL_EAPI_FN_easy_ssls_export, 0,  0,  0,  0 },
  { CURL_EAPI_FN_easy_ssls_import, 0,  0,  0,  0 },
  { CURL_EAPI_FN_easy_upkeep,      0,  0,  0,  0 },
  { CURL_EAPI_FN_ws_recv,          0,  1,  0,  0 },
  { CURL_EAPI_FN_ws_send,          0,  1,  0,  0 },
  { CURL_EAPI_FN_ws_start_frame,   0,  1,  0,  0 },
};

struct Curl_mapi_fn_props {
  Curl_mapi_fn fn;
  BIT(multi_is_killed); /* multi handle is killed during call */
  BIT(recurse);         /* may be called when another call is in progress */
  BIT(allow_ntfy_cb);   /* may be called during a notify callback */
};

static const struct Curl_mapi_fn_props mapi_fn_props[CURL_MAPI_FN_LAST] = {
  /* function                      kill rec ntfy */
  { CURL_MAPI_FN_multi_add_handle,    0,  0,   1 },
  { CURL_MAPI_FN_multi_assign,        0,  1,   1 },
  { CURL_MAPI_FN_multi_cleanup,       1,  0,   0 },
  { CURL_MAPI_FN_multi_fdset,         0,  0,   1 },
  { CURL_MAPI_FN_multi_get_handles,   0,  1,   1 },
  { CURL_MAPI_FN_multi_get_offt,      0,  1,   1 },
  { CURL_MAPI_FN_multi_info_read,     0,  1,   1 },
  { CURL_MAPI_FN_multi_perform,       0,  0,   0 },
  { CURL_MAPI_FN_multi_poll,          0,  0,   1 },
  { CURL_MAPI_FN_multi_remove_handle, 0,  0,   1 },
  { CURL_MAPI_FN_multi_setopt,        0,  0,   1 },
  { CURL_MAPI_FN_multi_socket_action, 0,  0,   0 },
  { CURL_MAPI_FN_multi_socket_all,    0,  0,   0 },
  { CURL_MAPI_FN_multi_socket,        0,  0,   0 },
  { CURL_MAPI_FN_multi_timeout,       0,  0,   1 },
  { CURL_MAPI_FN_multi_wait,          0,  0,   1 },
  { CURL_MAPI_FN_multi_waitfds,       0,  0,   1 },
};

struct Curl_cbapi_fn_props {
  Curl_cbapi_fn fn;
  BIT(is_event_cb);     /* is a multi event processing callback */
};

static const struct Curl_cbapi_fn_props
cbapi_fn_props[CURL_CBAPI_FN_LAST - CURL_CBAPI_FN_START] = {
  { CURL_CBAPI_FN_easy_chunk_bgn,             0 },
  { CURL_CBAPI_FN_easy_chunk_end,             0 },
  { CURL_CBAPI_FN_easy_closesocket,           0 },
  { CURL_CBAPI_FN_easy_cr_in_read,            0 },
  { CURL_CBAPI_FN_easy_cr_in_resume_from,     0 },
  { CURL_CBAPI_FN_easy_cw_out_cb,             0 },
  { CURL_CBAPI_FN_easy_fdebug,                0 },
  { CURL_CBAPI_FN_easy_fnmatch_data,          0 },
  { CURL_CBAPI_FN_easy_fopensocket,           0 },
  { CURL_CBAPI_FN_easy_fprereq,               0 },
  { CURL_CBAPI_FN_easy_fprogress,             0 },
  { CURL_CBAPI_FN_easy_fread_func,            0 },
  { CURL_CBAPI_FN_easy_fsockopt,              0 },
  { CURL_CBAPI_FN_easy_fsslctx,               0 },
  { CURL_CBAPI_FN_easy_fwrite_rtp,            0 },
  { CURL_CBAPI_FN_easy_fxferinfo,             0 },
  { CURL_CBAPI_FN_easy_ioctl_func,            0 },
  { CURL_CBAPI_FN_easy_resolver_start,        0 },
  { CURL_CBAPI_FN_easy_seek_func,             0 },
  { CURL_CBAPI_FN_easy_ssh_hostkeyfunc,       0 },
  { CURL_CBAPI_FN_easy_ssh_keyfunc,           0 },
  { CURL_CBAPI_FN_easy_trailer_callback,      0 },

  { CURL_CBAPI_FN_multi_ntfy_cb,              0 },
  { CURL_CBAPI_FN_multi_push_cb,              0 },
  { CURL_CBAPI_FN_multi_socket_cb,            1 },
  { CURL_CBAPI_FN_multi_timer_cb,             0 },
};

static bool eapi_in_event_cb(struct Curl_easy *data)
{
  struct Curl_multi *multi = data->multi;
  if(multi && multi->callstack.count) {
    size_t i;
    for(i = multi->callstack.count; i; --i) {
      if(multi->callstack.calls[i - 1].api_fn >= CURL_CBAPI_FN_START) {
        Curl_cbapi_fn fn = (Curl_cbapi_fn)multi->callstack.calls[i - 1].api_fn;
        if((fn < CURL_CBAPI_FN_LAST) &&
           cbapi_fn_props[fn - CURL_CBAPI_FN_START].is_event_cb)
          return TRUE;
      }
    }
  }
  return FALSE;
}

static bool mapi_in_ntfy_cb(struct Curl_multi *multi)
{
  if(multi && multi->callstack.count) {
    size_t i;
    for(i = multi->callstack.count; i; --i) {
      if(multi->callstack.calls[i - 1].api_fn == CURL_CBAPI_FN_multi_ntfy_cb)
        return TRUE;
    }
  }
  return FALSE;
}

bool Curl_api_multi_is_in_callback(struct Curl_multi *multi)
{
  if(multi && multi->callstack.count) {
    size_t i;
    for(i = multi->callstack.count; i; --i) {
      if(multi->callstack.calls[i - 1].api_fn >= CURL_CBAPI_FN_START)
        return TRUE;
    }
  }
  return FALSE;
}

bool Curl_api_is_in_callback(struct Curl_easy *data)
{
  if(data && data->multi) {
    return Curl_api_multi_is_in_callback(data->multi);
  }
  return FALSE;
}

bool Curl_eapi_enter(struct Curl_eapi_guard *guard,
                     CURL *curl,
                     Curl_eapi_fn fn,
                     CURLcode *presult)
{
  struct Curl_easy *data = curl;
  const struct Curl_eapi_fn_props *fn_props;
  uint16_t depth;
  CURLcode result = CURLE_OK;

  guard->entered = FALSE;
  guard->data = NULL;

  /* Verify that we got an easy handle we can work with. */
  if(!GOOD_EASY_HANDLE(data)) {
    result = CURLE_BAD_FUNCTION_ARGUMENT;
    goto out;
  }
  if(data->callstack.count >= CURL_EAPI_MAX_RECURSION) {
    result = CURLE_RECURSIVE_API_CALL;
    goto out;
  }
  if(fn >= CURL_EAPI_FN_LAST) {
    result = CURLE_BAD_FUNCTION_ARGUMENT;
    goto out;
  }
  fn_props = &eapi_fn_props[fn];
  DEBUGASSERT(fn_props->fn == fn);
  if(!fn_props->recurse) {
    if(data->callstack.count) {
#ifdef CURLVERBOSE
      DEBUGF(curl_mfprintf(stderr,
        "EAPI guard: calling %u with call to %u ongoing\n", (uint16_t)fn,
        data->callstack.calls[data->callstack.count-1].eapi_fn));
#endif
      result = CURLE_RECURSIVE_API_CALL;
      goto out;
    }
    if(data->multi && data->multi->callstack.count) {
#ifdef CURLVERBOSE

      DEBUGF(curl_mfprintf(stderr,
        "EAPI guard: calling %u with multi call to %u ongoing\n", (uint16_t)fn,
        data->multi->callstack.calls[data->multi->callstack.count-1].api_fn));
#endif
      result = CURLE_RECURSIVE_API_CALL;
      goto out;
    }
  }
  if(fn_props->no_event_cb && eapi_in_event_cb(data)) {
    /* Not allowed to be invoked while an event cb is ongoing */
#ifdef CURLVERBOSE
      DEBUGF(curl_mfprintf(stderr,
        "EAPI guard: calling %u while event callback ongoing\n",
        (uint16_t)fn));
#endif
    result = CURLE_RECURSIVE_API_CALL;
    goto out;
  }

  /* all fine, add to data's callstack */
  depth = data->callstack.count;
  data->callstack.count = (uint16_t)(depth + 1);
  data->callstack.calls[depth].eapi_fn = (uint16_t)fn;
  data->callstack.calls[depth].condition = 0;
  guard->depth = depth;
  if(!fn_props->data_is_killed)
    guard->data = data;
  guard->entered = TRUE;

out:
  if(presult)
    *presult = result;
  return (bool)guard->entered;
}

void Curl_eapi_leave(struct Curl_eapi_guard *guard)
{
  if(guard->entered) {
    /* guard->data is set when handle is supposed to stay alive during call */
    if(guard->data && GOOD_EASY_HANDLE(guard->data)) {
      if(guard->depth >= guard->data->callstack.count) {
        DEBUGASSERT(0); /* something very wrong */
      }
      else {
        if((guard->depth + 1) < guard->data->callstack.count) {
          DEBUGASSERT(0); /* someone forgot to clean up */
        }
        /* reset to depth the guard was entered in */
        guard->data->callstack.count = guard->depth;
      }
    }
    guard->entered = FALSE;
  }
}

bool Curl_mapi_enter(struct Curl_mapi_guard *guard,
                     CURLM *m,
                     Curl_mapi_fn fn,
                     CURLMcode *pmresult)
{
  struct Curl_multi *multi = m;
  const struct Curl_mapi_fn_props *fn_props;
  uint16_t depth;
  CURLMcode mresult = CURLM_OK;

  guard->entered = FALSE;
  guard->multi = NULL;

  /* Verify that we got an easy handle we can work with. */
  if(!GOOD_MULTI_HANDLE(multi)) {
    mresult = CURLM_BAD_FUNCTION_ARGUMENT;
    goto out;
  }
  if(multi->callstack.count >= CURL_MAPI_MAX_RECURSION) {
    mresult = CURLM_RECURSIVE_API_CALL;
    goto out;
  }
  if(fn >= CURL_MAPI_FN_LAST) {
    mresult = CURLM_BAD_FUNCTION_ARGUMENT;
    goto out;
  }
  fn_props = &mapi_fn_props[fn];
  DEBUGASSERT(fn_props->fn == fn);
  if(fn_props->allow_ntfy_cb && mapi_in_ntfy_cb(multi)) {
    /* explicitly allowed, even though normal recursion may not */
  }
  else if(!fn_props->recurse && multi->callstack.count) {
#ifdef CURLVERBOSE
      DEBUGF(curl_mfprintf(stderr,
        "MAPI guard: calling %u with call to %u ongoing\n", (uint16_t)fn,
        multi->callstack.calls[multi->callstack.count-1].api_fn));
#endif
    mresult = CURLM_RECURSIVE_API_CALL;
    goto out;
  }

  /* all fine, add to data's callstack */
  depth = multi->callstack.count;
  multi->callstack.count = (uint16_t)(depth + 1);
  multi->callstack.calls[depth].api_fn = (uint16_t)fn;
  multi->callstack.calls[depth].condition = 0;
  guard->depth = depth;
  if(!fn_props->multi_is_killed)
    guard->multi = multi;
  guard->entered = TRUE;

out:
  if(pmresult)
    *pmresult = mresult;
  return (bool)guard->entered;
}

void Curl_mapi_leave(struct Curl_mapi_guard *guard)
{
  if(guard->entered) {
    /* guard->data is set when handle is supposed to stay alive during call */
    if(guard->multi && GOOD_MULTI_HANDLE(guard->multi)) {
      if(guard->depth >= guard->multi->callstack.count) {
        DEBUGASSERT(0); /* something very wrong */
      }
      else {
        if((guard->depth + 1) < guard->multi->callstack.count) {
          DEBUGASSERT(0); /* someone forgot to clean up */
        }
        /* reset to depth the guard was entered in */
        guard->multi->callstack.count = guard->depth;
      }
    }
    guard->entered = FALSE;
  }
}

void Curl_cbapi_enter(struct Curl_mapi_guard *guard,
                      struct Curl_easy *data,
                      struct Curl_multi *multi,
                      Curl_cbapi_fn fn)
{
  uint16_t depth;

  guard->entered = FALSE;
  guard->multi = NULL;

  if(!multi)
    multi = data ? data->multi : NULL;
  /* if not multi is involved here, just leave */
  if(!multi)
    return;
  /* if multi callstack already at max depth, leave */
  if(multi->callstack.count >= CURL_MAPI_MAX_RECURSION)
    return;
  /* invalid callback specifier? */
  if((fn >= CURL_CBAPI_FN_LAST) || (fn < CURL_CBAPI_FN_START)) {
    DEBUGASSERT(0);
    return;
  }
  DEBUGASSERT(cbapi_fn_props[fn - CURL_CBAPI_FN_START].fn == fn);
  if(multi->callstack.count) {
    size_t i;
    for(i = multi->callstack.count; i; --i) {
      if(multi->callstack.calls[i - 1].api_fn == fn) {
        /* recursive invocation of the same callback */
        DEBUGASSERT(0);
        return;
      }
    }
  }

  /* all fine, add to data's callstack */
  depth = multi->callstack.count;
  multi->callstack.count = (uint16_t)(depth + 1);
  multi->callstack.calls[depth].api_fn = (uint16_t)fn;
  multi->callstack.calls[depth].condition = 0;
  guard->depth = depth;
  guard->multi = multi;
  guard->entered = TRUE;
}

void Curl_cbapi_leave(struct Curl_mapi_guard *guard)
{
  Curl_mapi_leave(guard);
}
