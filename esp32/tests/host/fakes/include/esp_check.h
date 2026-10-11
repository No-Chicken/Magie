#pragma once
#define ESP_RETURN_ON_FALSE(c,e,tag,...) do { (void)(tag);if(!(c))return (e); }while(0)
#define ESP_RETURN_ON_ERROR(c,tag,...) do { (void)(tag);int error=(c);if(error)return error; }while(0)
#define ESP_GOTO_ON_FALSE(c,e,label,tag,...) do { (void)(tag);if(!(c)){ret=(e);goto label;} }while(0)
#define ESP_GOTO_ON_ERROR(c,label,tag,...) do { (void)(tag);int error=(c);if(error){ret=error;goto label;} }while(0)
