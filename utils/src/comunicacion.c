#include <comunicacion.h>

//Funciones de config y logger. 
t_log *iniciar_logger(char *nombreArchivo, char *nombreProceso, bool consolaActiva, t_log_level nivelLog)
{
	t_log *nuevo_logger;
	nuevo_logger = log_create(nombreArchivo, nombreProceso, consolaActiva, nivelLog);
	if (nuevo_logger == NULL)
	{
		printf("El logger de %s no se creo correctamente\n", nombreProceso);
		exit(1);
	}

	return nuevo_logger;
}

t_config *iniciar_config(char *direccion_config)
{
	t_config *nuevo_config = config_create(direccion_config);
	if (nuevo_config == NULL)
	{
		printf("No se creo la config");
		exit(2);
	}

	return nuevo_config;
}

//FUNCIONES SERVIDOR.
int iniciar_servidor(char *puerto, t_log *logger)
{
	int socket_servidor;

	struct addrinfo hints, *servinfo;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;//AF_UNSPEC SERIA PARA PROBAR EL TP EN ENTORNO REAL.
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

    int addrinfoRet = getaddrinfo(NULL, puerto, &hints, &servinfo);
	if (addrinfoRet != 0) {
		log_error(logger, "ERROR en la funcion getaddrinfo.");
	}
    // Creamos el socket del servidor
    socket_servidor = socket(servinfo->ai_family, servinfo->ai_socktype, servinfo->ai_protocol);
	if (socket_servidor == -1) {
		log_error(logger, "ERROR en la funcion socket.");
	}

    setsockopt(socket_servidor, SOL_SOCKET, SO_REUSEADDR, &(int){1}, sizeof(int));

    // Asociamos el socket a un puerto
    int bindRet = bind(socket_servidor, servinfo->ai_addr, servinfo->ai_addrlen);
	if (bindRet == -1) {
		log_error(logger, "ERROR en la funcion bind.");
	}

	// Escuchamos las conexiones entrantes
    int listenRet = listen(socket_servidor, SOMAXCONN);
    if(listenRet  == -1)
    {
        log_error(logger, "ERROR en la funcion listen.");
    }else if(listenRet == 0)
    {
        log_trace(logger, "Servidor listo para escuchar clientes.");
    }

	freeaddrinfo(servinfo);

	return socket_servidor;
}

int esperar_cliente(int socket_servidor, t_log* logger)
{
	// Aceptamos un nuevo cliente.
	int socket_cliente = accept(socket_servidor, NULL, NULL);
    if(socket_cliente == -1)
    {
        log_error(logger,"ERROR al conectarse un nuevo cliente");
        abort();
    }

	log_info(logger, "Se conecto un cliente!");
	return socket_cliente;
}

op_code recibir_operacion(int socket_cliente)
{
	op_code cod_op;
	if(recv(socket_cliente, &cod_op, sizeof(op_code), MSG_WAITALL) > 0)
		return cod_op;
	else
	{
		close(socket_cliente);
		return -1;
	}
}

void* recibir_buffer(int* size, int socket_cliente)
{
	void* buffer;

	recv(socket_cliente, size, sizeof(int), MSG_WAITALL);
	buffer = malloc(*size);
	recv(socket_cliente, buffer, *size, MSG_WAITALL);

	return buffer;
}

char* recibir_mensaje(int socket_cliente, t_log *logger)
{

	// 1. Lee el código de operación primero
    op_code cod_op;
    if (recv(socket_cliente, &cod_op, sizeof(op_code), MSG_WAITALL) <= 0) {
        log_error(logger, "Error al recibir op_code en recibir_mensaje. Desconectado.");
        return NULL;
    }

    // 2. Verifica que sea un MENSAJE
    if (cod_op != MENSAJE) {
        log_warning(logger, "Se esperaba un MENSAJE (op_code %d) pero se recibió %d.", MENSAJE, cod_op);
        return NULL; // Devuelve NULL si no es un mensaje
    }

	int size;
	// La función recibir_buffer no está definida en el código que me pasaste,
	// pero asumo que existe y funciona así.
	char* buffer = recibir_buffer(&size, socket_cliente);
	if (size > 0) {
		log_info(logger, "Me llego el mensaje: %s", buffer);
	}
	return buffer;
}

//OK.
t_list* recibir_paquete(int socket_cliente)
{
	int size;
	int desplazamiento = 0;
	void * buffer;
	t_list* valores = list_create();
	int tamanio;

	buffer = recibir_buffer(&size, socket_cliente);
	while(desplazamiento < size)
	{
		memcpy(&tamanio, buffer + desplazamiento, sizeof(int));
		desplazamiento+=sizeof(int);
		char* valor = malloc(tamanio);
		memcpy(valor, buffer+desplazamiento, tamanio);
		desplazamiento+=tamanio;
		list_add(valores, valor);
	}
	free(buffer);
	return valores;
}

//FUNCIONES CLIENTE.
int crear_conexion(char *ip, char* puerto, t_log *logger)
{
	struct addrinfo hints;
	struct addrinfo *server_info;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

	int addrinfoRet = getaddrinfo(ip, puerto, &hints, &server_info);
	if (addrinfoRet != 0) {
		log_error(logger, "ERROR en la funcion getaddrinfo.");
		return -1;
	}
	// Creamos el socket.
	int socket_cliente = socket(server_info->ai_family, server_info->ai_socktype, server_info->ai_protocol);
	if (socket_cliente == -1) {
		log_error(logger, "ERROR en la funcion socket.");
		freeaddrinfo(server_info);
        return -1;
	}
	// Conectamos el socket
	int connectRet = connect(socket_cliente, server_info->ai_addr, server_info->ai_addrlen);
	if(connectRet == -1)
	{
	log_error(logger,"ERROR en la funcion connect.");
	freeaddrinfo(server_info);
	close(socket_cliente);
	return -1;
	}

	freeaddrinfo(server_info);

	return socket_cliente;
}

void* serializar_paquete(t_paquete* paquete, int bytes)
{
	void * serializar = malloc(bytes);
	int desplazamiento = 0;

	memcpy(serializar + desplazamiento, &(paquete->codigo_operacion), sizeof(int));
	desplazamiento+= sizeof(int);
	memcpy(serializar + desplazamiento, &(paquete->buffer->size), sizeof(int));
	desplazamiento+= sizeof(int);
	memcpy(serializar + desplazamiento, paquete->buffer->stream, paquete->buffer->size);
	desplazamiento+= paquete->buffer->size;

	return serializar;
}

void enviar_mensaje(char* mensaje, int socket_cliente)
{
	t_paquete* paquete = malloc(sizeof(t_paquete));

	paquete->codigo_operacion = MENSAJE;
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = strlen(mensaje) + 1;
	paquete->buffer->stream = malloc(paquete->buffer->size);
	memcpy(paquete->buffer->stream, mensaje, paquete->buffer->size);

	int bytes = paquete->buffer->size + 2*sizeof(int);

	void* a_enviar = serializar_paquete(paquete, bytes);

	send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
	eliminar_paquete(paquete);
}

//OK.
t_buffer * crear_buffer()
{
	t_buffer *buffer = malloc(sizeof(t_buffer));

	if (!buffer) { printf("No se pudo reservar buffer\n"); exit(1); }
	assert(buffer != NULL); //Comprobar que no sea nulo.

	buffer->size = 0;
	buffer->stream = NULL;
	
	return buffer;
}
//OK.
t_paquete* crear_paquete(op_code codigo)
{
	t_paquete* paquete = malloc(sizeof(t_paquete));
	  // VERIFICACIÓN AÑADIDA
    if (paquete == NULL) {
        // Informamos del error y devolvemos NULL para que el llamador lo maneje.
        perror("Error al alocar memoria para el paquete");
        return NULL; 
    }
	paquete->codigo_operacion = codigo;
	paquete->buffer = crear_buffer();

	    // Ahora también es buena idea verificar el buffer
    if (paquete->buffer == NULL) {
        perror("Error: crear_buffer falló");
        free(paquete); // Liberamos la memoria que sí se pudo alocar
        return NULL;
    }

	return paquete;
}
//OK.
void agregar_a_paquete(t_paquete* paquete, void* valor, int tamanio)
{
	if (!paquete) { printf("❌ paquete NULL\n"); return; }
    if (!paquete->buffer) { printf("❌ buffer NULL\n"); return; }
    if (!valor) { printf("❌ valor NULL\n"); return; }

    printf("Agregando valor de %d bytes: '%s'\n", tamanio, (char*)valor);

    paquete->buffer->stream = realloc(paquete->buffer->stream,
                                      paquete->buffer->size + tamanio + sizeof(int));
    if (!paquete->buffer->stream) {
        printf("Error realloc\n");
        return;
    }

    memcpy(paquete->buffer->stream + paquete->buffer->size, &tamanio, sizeof(int));
    memcpy(paquete->buffer->stream + paquete->buffer->size + sizeof(int), valor, tamanio);
    paquete->buffer->size += tamanio + sizeof(int);
}

//OK.
int enviar_paquete(t_paquete* paquete, int socket_cliente)
{
	int bytes = paquete->buffer->size + 2*sizeof(int);
	void* a_enviar = serializar_paquete(paquete, bytes);

	int resultado = send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
	return resultado;
}

//OK.
void eliminar_paquete(t_paquete* paquete)
{
	free(paquete->buffer->stream);
	free(paquete->buffer);
	free(paquete);
}

//OK.
void liberar_conexion(int socket_cliente)
{
	close(socket_cliente);
}

void terminar_programa(int conexion, t_log *logger, t_config *config)
{
	log_destroy(logger);
	config_destroy(config);
	liberar_conexion(conexion);
}

//Instrucciones a paquetes.

//Aprovechamos agrear_a_paquete pero solo que ahora serializa campos específicos de una instrucción.
void agregar_instruccion_a_paquete(t_paquete* paquete, t_instruccion* instruccion) {
    // Serializamos cada campo de la instrucción.
    agregar_a_paquete(paquete, instruccion->comando, strlen(instruccion->comando) + 1);
    agregar_a_paquete(paquete, instruccion->tabla, strlen(instruccion->tabla) + 1);
    agregar_a_paquete(paquete, &(instruccion->parametro1), sizeof(int));
    if (instruccion->parametro2 != NULL)
        agregar_a_paquete(paquete, instruccion->parametro2, strlen(instruccion->parametro2) + 1);
    else {
        // Si no hay parámetro 2, enviamos un tamaño 0
        int cero = 0;
        agregar_a_paquete(paquete, &cero, sizeof(int));
    }
}

//Esta función hace el trabajo inverso de agregar_instruccion_a_paquete(): desarma el buffer recibido y reconstruye las estructuras t_instruccion.
t_list* recibir_instrucciones(int socket_cliente) {
    t_list* lista = list_create();
    int size;
    void* buffer = recibir_buffer(&size, socket_cliente);
    int desplazamiento = 0;

    while (desplazamiento < size) {
        t_instruccion* instruccion = malloc(sizeof(t_instruccion));

        // 1) comando
        int tam;
        memcpy(&tam, buffer + desplazamiento, sizeof(int));
        desplazamiento += sizeof(int);
        instruccion->comando = malloc(tam);
        memcpy(instruccion->comando, buffer + desplazamiento, tam);
        desplazamiento += tam;

        // 2) tabla
        memcpy(&tam, buffer + desplazamiento, sizeof(int));
        desplazamiento += sizeof(int);
        instruccion->tabla = malloc(tam);
        memcpy(instruccion->tabla, buffer + desplazamiento, tam);
        desplazamiento += tam;

        // 3) parametro1
        memcpy(&(instruccion->parametro1), buffer + desplazamiento, sizeof(int));
        desplazamiento += sizeof(int);

        // 4) parametro2
        memcpy(&tam, buffer + desplazamiento, sizeof(int));
        desplazamiento += sizeof(int);
        if (tam > 0) {
            instruccion->parametro2 = malloc(tam);
            memcpy(instruccion->parametro2, buffer + desplazamiento, tam);
            desplazamiento += tam;
        } else instruccion->parametro2 = NULL;

        list_add(lista, instruccion);
    }

    free(buffer);
    return lista;
}
