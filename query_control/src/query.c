#include <query.h>

/* 
COMANDO PARA DEBUGGEAR DEBAJO:
./bin/query_control ./src/archivo_config ./src/demo.qry 5 
*/

t_log *logger_query;
t_config* config_query;
t_list* leer_instrucciones_query(char* path_query) {
	FILE* archivo = fopen(path_query, "r");
	if (archivo == NULL) {
		perror("Error al abrir el archivo de query");
		return NULL;
	}
	t_list* instrucciones = list_create();
	char* linea = NULL;
	size_t len = 0;
	while (getline(&linea, &len, archivo) != -1) {
		// Sacar salto de línea
		linea[strcspn(linea, "\n")] = 0;
		if (strlen(linea) > 0)
			list_add(instrucciones, strdup(linea));
	}
	free(linea);
	fclose(archivo);
	return instrucciones;
}

int main(int argc, char* argv[])
{

	char* archivo_config;
    char* archivo_query;
    int prioridad;

    // Si no se pasan argumentos → modo debug 
    if (argc < 4) {
        printf("⚙️  Modo debug activado (sin argumentos)\n");
        archivo_config = "./src/archivo_config";
        archivo_query  = "./src/demo.qry";
        prioridad      = 5;
    } else {
        archivo_config = argv[1]; 
        archivo_query  = argv[2];
        prioridad      = atoi(argv[3]);
    }
	//DESPUES DESCOMENTAR
	// if (argc < 4) {
    //     printf("Uso: %s [archivo_config] [archivo_query] [prioridad]\n", argv[0]);
	// 	return EXIT_FAILURE;
    // }
	
	// char* archivo_config = argv[1]; 
    // char* archivo_query = argv[2];
    // int prioridad = atoi(argv[3]);

	//Iniciando logger
	logger_query = iniciar_logger("Query.log", "QUERY-LOG", 1, LOG_LEVEL_INFO);
	config_query = iniciar_config("archivo_config");

    char* ip_master = config_get_string_value(config_query, "IP_MASTER");
    char* puerto_master = config_get_string_value(config_query, "PUERTO_MASTER");
	char* log_level = config_get_string_value(config_query, "LOG_LEVEL");

	log_info(logger_query, "Archivo config leido correctamente. IP=%s, PUERTO=%s, LOG_LEVEL=%s", 
		ip_master, puerto_master, log_level);

	//Conectando con master
	int conexion_master = crear_conexion(ip_master, puerto_master, logger_query);
	if (conexion_master != -1) {
	log_info(logger_query, "## Conexión al Master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master);
    }else {
		log_error(logger_query, "No se pudo conectar al Master");
        return EXIT_FAILURE;
	}
	
	//Avisa al master tipo de cliente 2 (2 = query)
	int tipo = 2;
    send(conexion_master, &tipo, sizeof(int), 0);

	//Enviar path al query VIEJO
	// send(conexion_master, archivo_query, 256, 0);
	t_list* instrucciones = leer_instrucciones_query(archivo_query);
    if (instrucciones == NULL || list_size(instrucciones) == 0) {
        log_error(logger_query, "No se pudieron leer instrucciones del archivo %s", archivo_query);
        terminar_programa(conexion_master, logger_query, config_query);
        return EXIT_FAILURE;
    }

    log_info(logger_query, "Archivo .qry leído correctamente (%d instrucciones)", list_size(instrucciones));
	send(conexion_master, &prioridad, sizeof(int), 0);

	
	printf("[query.c] Offset de buffer: %zu\n", offsetof(t_paquete, buffer));
	// Ahora enviamos las instrucciones en un paquete QUERY_INSTRUCCION
    t_paquete* paquete = crear_paquete(QUERY_INSTRUCCION);
	if (paquete->buffer == NULL) {
    printf("❌ ERROR: el buffer no fue creado correctamente\n");
    exit(EXIT_FAILURE);
	}
	printf("✅ Buffer inicializado: size=%d, stream=%p\n", paquete->buffer->size, paquete->buffer->stream);
	for (int i = 0; i < list_size(instrucciones); i++) {
        char* instruccion = list_get(instrucciones, i);
        agregar_a_paquete(paquete, instruccion, strlen(instruccion) + 1);
    }
	
	enviar_paquete(paquete, conexion_master);
    eliminar_paquete(paquete);
	
	log_info(logger_query, "## Solicitud de envio de Query: %d, prioridad: %d", list_size(instrucciones), prioridad);

	list_destroy_and_destroy_elements(instrucciones, free);

	//Loop de espera de mensaje del master

	while(1){
		char* mensaje = recibir_mensaje(conexion_master, logger_query);
		if (mensaje == NULL){
			log_error(logger_query, "Se cerro la conexion con el Master");
			break;
		}

		if (strcmp(mensaje, "QUERY_ASSIGNED") == 0){
			log_info(logger_query, "Query aisgnado al Worker");
		} else if (strncmp(mensaje, "LECTURA", 8) == 0){
			char file[64], contenido[128];
			sscanf(mensaje, "LECTURA:%63[^:]:%127[^\n]", file, contenido);
			log_info(logger_query, "## Lectura realizada: Archivo <%s>, contenido: <%s>", file, contenido);
		} else if (strncmp(mensaje, "FINALIZADA:", 11) == 0) {
            char motivo[128];
            sscanf(mensaje, "FINALIZADA:%127[^\n]", motivo);
            log_info(logger_query, "## Query Finalizada - %s", motivo);
            free(mensaje);
            break;
		}

		free(mensaje);
	}

	terminar_programa(conexion_master, logger_query, config_query);

	return 0;
}